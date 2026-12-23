#include "PluginMountTestSupport.h"

#include <AssetDatabase/AssetIndexCache.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectCookPluginMounts.h>
#include <AssetDatabase/ProjectPluginMounts.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>

// 플러그인 콘텐츠 마운트의 목록 시험이다(Docs/Design/AssetSystem 4.8절 1–3·5·6·8): 경로 표기,
// 배치의 마운트 목록과 참조 방향, 디스크에서 모으기, 색인과 색인 캐시, 쿠킹 대상에서 꺼지는
// 플러그인.
using namespace rocks;
namespace plugin_mount_tests_file {

using namespace rocks::plugin_mount_test;

namespace {

constexpr StringView ProjectRoot = IsWindows ? "C:/PluginMounts/Project" : "/PluginMounts/Project";
constexpr StringView EngineRoot = IsWindows ? "C:/PluginMounts/Engine" : "/PluginMounts/Engine";

// 디스크 프로젝트다: `Project/Scene.rocksproject`, `Project/Plugins`,
// `Engine/Plugins`(TempProject가 끝에 모두 지운다).
struct PluginDisk {
    explicit PluginDisk(Allocator& sceneAllocator, const char* tag) noexcept
        : allocator(sceneAllocator), root(tag), layout(sceneAllocator) {
        auto project = TryFormat(allocator, "{}/Project", root.Root());
        auto engine = TryFormat(allocator, "{}/Engine", root.Root());
        ready = root.made && project && engine && MakeFolder("Project") && MakeFolder("Engine") &&
                WriteProject("") &&
                layout.Initialize(project.Value().View(), engine.Value().View());
    }

    bool MakeFolder(StringView relative) noexcept {
        auto path = TryFormat(allocator, "{}/{}", root.Root(), relative);
        return path && platform::MakeDirectoryTree(platform::PhysicalFileSystem(),
                                                   path.Value().View().Data(),
                                                   path.Value().View().ByteCount());
    }

    bool WriteText(StringView relative, StringView text) noexcept {
        auto path = TryFormat(allocator, "{}/{}", root.Root(), relative);
        platform::File file;
        return path &&
               file.Open(platform::PhysicalFileSystem(), path.Value().View().Data(),
                         path.Value().View().ByteCount(), platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
    }

    // plugins는 기술자 `plugins` 배열의 안쪽이다.
    bool WriteProject(StringView plugins) noexcept {
        auto text = TryFormat(allocator,
                              "{{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": "
                              "[{}] }}\n",
                              plugins);
        return text && WriteText("Project/Scene.rocksproject", text.Value().View());
    }

    // side("Project"·"Engine")의 Plugins에 플러그인을 쓴다. extra는 기술자에 더할 칸(", "로
    // 시작)이다.
    bool WritePlugin(StringView side, StringView name, bool content,
                     StringView extra = {}) noexcept {
        auto folder = TryFormat(allocator, "{}/Plugins/{}", side, name);
        auto contentFolder = TryFormat(allocator, "{}/Plugins/{}/Content", side, name);
        auto file = TryFormat(allocator, "{}/Plugins/{}/{}.rocksplugin", side, name, name);
        auto text = TryFormat(allocator,
                              "{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                              "\"friendlyName\": \"{}\"{} }}\n",
                              name, extra);
        return folder && contentFolder && file && text && MakeFolder(folder.Value().View()) &&
               (!content || MakeFolder(contentFolder.Value().View())) &&
               WriteText(file.Value().View(), text.Value().View());
    }

    Allocator& allocator;
    TempProject root;
    ProjectLayout layout;
    bool ready = false;
};

const PluginMountDesc* FindMountDesc(Span<const PluginMountDesc> mounts, StringView name) noexcept {
    for (const PluginMountDesc& mount : mounts) {
        if (mount.name == name) {
            return &mount;
        }
    }

    return nullptr;
}

} // namespace

// 경로 표기(4.8절 3): ParseLogicalPath는 꼴만 보고 마운트 이름을 그대로 두며 키를 접는다. 배치의
// ParsePath는 마운트의 철자로 맞추고, 없는 마운트는 UnknownMount다. MountOf는 번호나 None이다.
TEST(LogicalPath_PluginMountSpelling) {
    SystemAllocator allocator;
    LogicalPathFailure failure;
    auto plain = ParseLogicalPath(allocator, "/fishing/Rods/Rod", &failure);
    REQUIRE(plain);
    CHECK(plain.Value().Text() == "/fishing/Rods/Rod" && plain.Value().Mount() == "/fishing");
    CHECK(plain.Value().Key() == "fishing/rods/rod" && plain.Value().MountKey() == "fishing");
    CHECK(plain.Value().Relative() == "Rods/Rod" && plain.Value().Name() == "Rod" &&
          plain.Value().Directory() == "/fishing/Rods");

    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(ProjectRoot, EngineRoot));
    CHECK(layout.MountOf(plain.Value()) == AssetMount::None);
    CHECK(!layout.ParsePath("/Fishing/Rod", &failure) &&
          failure.error == LogicalPathError::UnknownMount);

    REQUIRE(MountScenePlugins(layout));
    CHECK(layout.MountOf(plain.Value()) == FishingMount);
    const StringView spellings[] = {"/fishing/Rods/Rod", "/FISHING/Rods/Rod", "/Fishing/Rods/Rod"};
    for (const StringView spelling : spellings) {
        failure.error = LogicalPathError::TooLong;
        auto parsed = layout.ParsePath(spelling, &failure);
        REQUIRE(parsed);
        CHECK(parsed.Value().Text() == "/Fishing/Rods/Rod" && parsed.Value().Mount() == "/Fishing");
        CHECK(parsed.Value() == plain.Value() && failure.error == LogicalPathError::None);
    }

    // 다른 규칙 위반은 마운트보다 먼저다.
    CHECK(!layout.ParsePath("/Nowhere/Bad Name", &failure) &&
          failure.error == LogicalPathError::InvalidComponent && failure.component == 1);
    CHECK(!layout.ParsePath("/Fishing", &failure) &&
          failure.error == LogicalPathError::MissingName);
}

// 배치의 마운트 목록(4.8절 1): 번호는 이름 순서, 폴더·표시 폴더·소유자, 파일 경로 왕복, 없는
// 마운트, 거부(이전 값 그대로)와 상한, 다시 Initialize하면 비움, 할당 실패.
TEST(ProjectLayout_PluginMounts) {
    SystemAllocator allocator;
    ProjectLayout layout(allocator);
    const PluginMountDesc early[] = {{.name = "Fishing", .directory = ProjectRoot}};
    CHECK(layout.SetPlugins(early).Error() == ErrorCode::InvalidArgument);
    REQUIRE(layout.Initialize(ProjectRoot, EngineRoot));
    CHECK(layout.MountCount() == AssetMountIndex(AssetMount::FirstPlugin));
    CHECK(!layout.HasMount(AssetMount::FirstPlugin) &&
          layout.MountName(AssetMount::FirstPlugin).IsEmpty());
    REQUIRE(MountScenePlugins(layout));
    REQUIRE(layout.MountCount() == SceneMountCount);

    struct Expected {
        AssetMount mount;
        const char* name;
        const char* key;
        const char* label;
        AssetMountOwner owner;
    };
    const Expected mounts[] = {
        {AssetMount::Game, "/Game", "game", "", AssetMountOwner::Project},
        {AssetMount::Engine, "/Engine", "engine", "Engine/", AssetMountOwner::Engine},
        {FishingMount, "/Fishing", "fishing", "Plugins/Fishing/", AssetMountOwner::Project},
        {OceanMount, "/Ocean", "ocean", "Engine/Plugins/Ocean/", AssetMountOwner::Engine},
        {RacingMount, "/Racing", "racing", "Plugins/Racing/", AssetMountOwner::Project},
        {WaterMount, "/Water", "water", "Engine/Plugins/Water/", AssetMountOwner::Engine}};
    for (const Expected& item : mounts) {
        CHECK(layout.HasMount(item.mount) && layout.MountName(item.mount) == item.name);
        CHECK(layout.MountKey(item.mount) == item.key &&
              layout.MountLabel(item.mount) == item.label);
        CHECK(layout.MountOwner(item.mount) == item.owner &&
              layout.IsEngineOwned(item.mount) == (item.owner == AssetMountOwner::Engine));
        CHECK(layout.FindMount(item.key) == item.mount);
        auto parsed = layout.ParseMount(item.name);
        REQUIRE(parsed);
        CHECK(parsed.Value() == item.mount);
    }

    auto fishing = TryFormat(allocator, "{}/Plugins/Fishing", ProjectRoot);
    REQUIRE(fishing);
    CHECK(layout.PluginDirectory(FishingMount) == fishing.Value().View() &&
          layout.PluginDirectory(AssetMount::Game).IsEmpty());
    CHECK(layout.ContentDirectory(FishingMount).StartsWith(fishing.Value().View()) &&
          layout.ContentDirectory(FishingMount).EndsWith("/Content") &&
          layout.MountConfigDirectory(FishingMount).EndsWith("Fishing/Config"));

    // 파일 경로 왕복.
    auto rod = layout.ParsePath("/Fishing/Rods/Rod");
    REQUIRE(rod);
    String file(allocator);
    REQUIRE(layout.TryMakeFilePath(rod.Value(), file));
    auto expected = TryFormat(allocator, "{}/Plugins/Fishing/Content/Rods/Rod.rasset", ProjectRoot);
    REQUIRE(expected);
    CHECK(file.View() == expected.Value().View());
    auto back = layout.TryMakeLogicalPath(FishingMount, "Rods/Rod.rasset");
    REQUIRE(back);
    CHECK(back.Value().Text() == "/Fishing/Rods/Rod");
    auto folder = layout.TryMakeFolderPath(WaterMount, "Waves");
    REQUIRE(folder);
    CHECK(folder.Value().Text() == "/Water/Waves");

    // 없는 마운트.
    CHECK(!layout.HasMount(AssetMountAt(SceneMountCount)) && !layout.HasMount(AssetMount::None));
    CHECK(layout.ContentDirectory(AssetMount::None).IsEmpty() &&
          layout.MountLabel(AssetMount::None).IsEmpty());
    CHECK(!layout.TryMakeLogicalPath(AssetMount::None, "Rod.rasset"));

    // 거부는 이전 목록을 남긴다.
    struct Rejected {
        PluginMountDesc desc;
        ErrorCode error;
    };
    const Rejected rejected[] = {
        {{.name = "Bad Name", .directory = ProjectRoot}, ErrorCode::InvalidArgument},
        {{.name = "", .directory = ProjectRoot}, ErrorCode::InvalidArgument},
        {{.name = "GAME", .directory = ProjectRoot}, ErrorCode::InvalidArgument},
        {{.name = "Engine", .directory = ProjectRoot}, ErrorCode::InvalidArgument},
        {{.name = "Boats", .directory = ""}, ErrorCode::InvalidArgument}};
    for (const Rejected& item : rejected) {
        auto set = layout.SetPlugins(Span<const PluginMountDesc>(&item.desc, 1));
        CHECK(!set && set.Error() == item.error && layout.MountCount() == SceneMountCount);
    }

    const PluginMountDesc twice[] = {{.name = "Boats", .directory = ProjectRoot},
                                     {.name = "BOATS", .directory = ProjectRoot}};
    CHECK(layout.SetPlugins(twice).Error() == ErrorCode::AlreadyExists);
    Array<String> names(allocator);
    Array<PluginMountDesc> many(allocator);
    for (usize index = 0; index <= MaxPluginMounts; ++index) {
        auto name = TryFormat(allocator, "Plugin{}", index);
        REQUIRE(name);
        REQUIRE(names.TryPushBack(Move(name.Value())));
    }

    for (const String& name : names) {
        REQUIRE(many.TryPushBack(PluginMountDesc{.name = name.View(), .directory = ProjectRoot}));
    }

    CHECK(layout.SetPlugins(many.View()).Error() == ErrorCode::CapacityExceeded);
    CHECK(layout.MountCount() == SceneMountCount && layout.FindMount("fishing") == FishingMount);
    REQUIRE(layout.SetPlugins(many.View().Mid(0, MaxPluginMounts)));
    CHECK(layout.MountCount() == AssetMountIndex(AssetMount::FirstPlugin) + MaxPluginMounts &&
          layout.FindMount("plugin0") == AssetMount::FirstPlugin);

    // 다시 Initialize하면 플러그인이 사라진다.
    REQUIRE(layout.Initialize(ProjectRoot, EngineRoot));
    CHECK(layout.MountCount() == AssetMountIndex(AssetMount::FirstPlugin) &&
          layout.FindMount("fishing") == AssetMount::None);

    // 엔진 소유 플러그인은 엔진 디렉터리가 있는 배치에만 건다.
    ProjectLayout projectOnly(allocator);
    REQUIRE(projectOnly.Initialize(ProjectRoot, StringView()));
    const PluginMountDesc engineOwned[] = {
        {.name = "Water", .directory = EngineRoot, .owner = AssetMountOwner::Engine}};
    CHECK(projectOnly.SetPlugins(engineOwned).Error() == ErrorCode::InvalidArgument);

    // 할당 실패는 이전 목록을 남긴다.
    test::NFailAllocator failing(allocator);
    ProjectLayout failLayout(failing);
    REQUIRE(failLayout.Initialize(ProjectRoot, EngineRoot));
    const PluginMountDesc boats[] = {{.name = "Boats", .directory = ProjectRoot}};
    REQUIRE(failLayout.SetPlugins(boats));
    const StringView needs[] = {"Boats"};
    const PluginMountDesc ships[] = {
        {.name = "Ships", .directory = ProjectRoot, .dependencies = needs}};
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto set = failLayout.SetPlugins(ships);
        failing.DisableFailure();
        if (set) {
            break;
        }

        ++failures;
        CHECK(set.Error() == ErrorCode::OutOfMemory &&
              failLayout.FindMount("boats") == AssetMount::FirstPlugin);
    }

    CHECK(failures > 0 && failLayout.FindMount("ships") == AssetMount::FirstPlugin);
}

// 참조 방향의 모든 칸(4.8절 5): 행이 참조하는 쪽, 열이 대상이다(번호 순서 — Game, Engine, Fishing,
// Ocean, Racing, Water). 없는 마운트는 어느 쪽이든 거짓이다.
TEST(ProjectLayout_ReferenceRules) {
    SystemAllocator allocator;
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(ProjectRoot, EngineRoot));
    REQUIRE(MountScenePlugins(layout));
    constexpr bool Allowed[SceneMountCount][SceneMountCount] = {
        // Game  Engine Fishing Ocean  Racing Water
        {true, true, false, true, true, true},     // Game: 게임 기능만 못 본다
        {false, true, false, false, false, false}, // Engine: 자기만
        {true, true, true, false, true, true},     // Fishing: Racing·Water를 적었다
        {false, true, false, true, false, true},   // Ocean: Water를 적었다
        {true, true, false, false, true, false},   // Racing: 아무 플러그인도 적지 않았다
        {false, true, false, false, false, true}}; // Water
    for (usize from = 0; from < SceneMountCount; ++from) {
        for (usize to = 0; to < SceneMountCount; ++to) {
            CHECK(layout.CanReference(AssetMountAt(from), AssetMountAt(to)) == Allowed[from][to]);
        }

        CHECK(!layout.CanReference(AssetMountAt(from), AssetMount::None) &&
              !layout.CanReference(AssetMount::None, AssetMountAt(from)));
    }
}

// 디스크에서 모으기(4.8절 1): 켠 것만, `Content`가 있는 것만, 소유자·게임 기능·의존 이름. 엔진 전용
// 배치는 비고, 틀린 기술자·모르는 플러그인·콘텐츠 이름이 될 수 없는 이름은 이유를 적은 오류이며
// 목록이 빈다. MountProjectPlugins는 모아 바로 건다.
TEST(ProjectPluginMounts_Collect) {
    SystemAllocator allocator;
    PluginDisk disk(allocator, "plugin-mount-collect");
    REQUIRE(disk.ready);
    ProjectPluginMounts plugins(allocator);
    REQUIRE(plugins.Collect(disk.layout));
    CHECK(plugins.Mounts().IsEmpty() && plugins.ErrorText().IsEmpty());

    // 프로젝트 안쪽 폴더로 연 배치는 위쪽 프로젝트를 찾아 쓰지 않는다.
    auto inside = TryFormat(allocator, "{}/Inside", disk.layout.Root());
    ProjectLayout nested(allocator);
    REQUIRE(inside && disk.MakeFolder("Project/Inside"));
    REQUIRE(nested.Initialize(inside.Value().View(), disk.layout.EngineDirectory()));
    CHECK(plugins.Collect(nested).Error() == ErrorCode::NotFound);
    CHECK(plugins.ErrorText().Contains("Inside", StringComparison::CaseSensitive));

    REQUIRE(disk.WritePlugin("Engine", "Water", true));
    REQUIRE(disk.WritePlugin("Project", "Racing", true, ", \"enabledByDefault\": true"));
    REQUIRE(disk.WritePlugin("Project", "Fishing", true,
                             ", \"gameFeature\": { \"initialState\": \"Registered\" }, "
                             "\"plugins\": [ { \"name\": \"Water\", \"enabled\": true } ]"));
    REQUIRE(disk.WritePlugin("Project", "NoContent", false, ", \"enabledByDefault\": true"));
    REQUIRE(disk.WritePlugin("Project", "Idle", true));
    // Fishing을 켜면 의존 Water도 켜진다. Idle은 꺼져 있고 NoContent에는 Content가 없다.
    REQUIRE(disk.WriteProject("{ \"name\": \"Fishing\", \"enabled\": true }"));
    REQUIRE(plugins.Collect(disk.layout));
    CHECK(plugins.Mounts().Size() == 3 && plugins.ErrorText().IsEmpty());
    const PluginMountDesc* fishing = FindMountDesc(plugins.Mounts(), "Fishing");
    const PluginMountDesc* water = FindMountDesc(plugins.Mounts(), "Water");
    const PluginMountDesc* racing = FindMountDesc(plugins.Mounts(), "Racing");
    REQUIRE(fishing != nullptr && water != nullptr && racing != nullptr);
    CHECK(fishing->owner == AssetMountOwner::Project && fishing->gameFeature &&
          fishing->dependencies.Size() == 1 && fishing->dependencies[0] == "Water");
    CHECK(water->owner == AssetMountOwner::Engine && !water->gameFeature &&
          water->dependencies.IsEmpty());
    CHECK(racing->owner == AssetMountOwner::Project && !racing->gameFeature);

    String error(allocator);
    REQUIRE(MountProjectPlugins(disk.layout, error));
    CHECK(error.IsEmpty() && disk.layout.MountCount() == 5);
    const AssetMount fishingMount = disk.layout.FindMount("fishing");
    const AssetMount waterMount = disk.layout.FindMount("water");
    CHECK(disk.layout.MountLabel(fishingMount) == "Plugins/Fishing/" &&
          disk.layout.MountLabel(waterMount) == "Engine/Plugins/Water/");
    CHECK(disk.layout.CanReference(fishingMount, waterMount) &&
          !disk.layout.CanReference(AssetMount::Game, fishingMount));

    // 엔진 전용 배치에는 플러그인이 없다.
    ProjectLayout engineOnly(allocator);
    REQUIRE(engineOnly.Initialize(StringView(), disk.layout.EngineDirectory()));
    REQUIRE(MountProjectPlugins(engineOnly, error));
    CHECK(engineOnly.MountCount() == AssetMountIndex(AssetMount::FirstPlugin));

    // 콘텐츠 이름이 될 수 없는 플러그인 이름("_"로 시작)은 Content가 있을 때만 오류다.
    REQUIRE(disk.WritePlugin("Project", "_Tools", false, ", \"enabledByDefault\": true"));
    CHECK(plugins.Collect(disk.layout));
    REQUIRE(disk.WritePlugin("Project", "_Tools", true, ", \"enabledByDefault\": true"));
    auto named = plugins.Collect(disk.layout);
    CHECK(!named && named.Error() == ErrorCode::InvalidArgument && plugins.Mounts().IsEmpty());
    CHECK(plugins.ErrorText().Contains("_Tools.rocksplugin") &&
          plugins.ErrorText().Contains("its name cannot be a content path component"));
    REQUIRE(disk.WritePlugin("Project", "_Tools", true));
    REQUIRE(plugins.Collect(disk.layout));

    // 모르는 플러그인을 켜면 해석 오류다. 실패한 MountProjectPlugins는 배치를 바꾸지 않는다.
    REQUIRE(disk.WriteProject("{ \"name\": \"NoSuchPlugin\", \"enabled\": true }"));
    auto unknown = MountProjectPlugins(disk.layout, error);
    CHECK(!unknown && error.View().Contains("NoSuchPlugin") && disk.layout.MountCount() == 5);

    // 깨진 기술자.
    REQUIRE(disk.WriteProject(""));
    REQUIRE(
        disk.WriteText("Project/Plugins/Racing/Racing.rocksplugin", "{ \"fileVersion\": 1 }\n"));
    auto broken = plugins.Collect(disk.layout);
    CHECK(!broken && plugins.ErrorText().Contains("Racing.rocksplugin") &&
          plugins.Mounts().IsEmpty());
}

// 쿠킹 대상에서 꺼지는 플러그인(4.8절 8): 타깃 조건이 게임을 빼면 꺼진 마운트로 나오고, 어느
// 구성에서든 켜지면 켜진 것이다. 대상에서만 켜진 플러그인에 Content가 있으면 오류다. 플러그인이
// 있는데 모르는 프로파일이면 Unsupported다.
TEST(ProjectCookPluginMounts_Disabled) {
    SystemAllocator allocator;
    PluginDisk disk(allocator, "plugin-mount-cook");
    REQUIRE(disk.ready);
    ProjectCookPluginMounts cook(allocator);
    REQUIRE(cook.Collect(disk.layout, "NoSuchProfile"));
    CHECK(cook.Disabled().IsEmpty());

    REQUIRE(disk.WritePlugin("Project", "Fishing", true));
    REQUIRE(disk.WritePlugin("Project", "Tools", true));
    REQUIRE(disk.WritePlugin("Project", "Traces", true));
    // Traces의 구성은 이 빌드의 구성을 품어야 에디터에서도 켜진다.
    constexpr StringView Configuration = ROCKS_BUILD_DEBUG         ? "Debug"
                                         : ROCKS_BUILD_DEVELOPMENT ? "Development"
                                                                   : "Release";
    auto references = TryFormat(allocator,
                                "{{ \"name\": \"Fishing\", \"enabled\": true }}, {{ \"name\": "
                                "\"Tools\", \"enabled\": true, \"targets\": [\"Editor\"] }}, {{ "
                                "\"name\": \"Traces\", \"enabled\": true, \"configurations\": "
                                "[\"{}\"] }}",
                                Configuration);
    REQUIRE(references);
    REQUIRE(disk.WriteProject(references.Value().View()));
    String error(allocator);
    REQUIRE(MountProjectPlugins(disk.layout, error));
    CHECK(disk.layout.MountCount() == 5);
    REQUIRE(cook.Collect(disk.layout, "Windows"));
    CHECK(cook.Disabled().Size() == 1 &&
          disk.layout.MountName(cook.Disabled()[0]) == StringView("/Tools"));
    auto unknown = cook.Collect(disk.layout, "NoSuchProfile");
    CHECK(!unknown && unknown.Error() == ErrorCode::Unsupported && cook.Disabled().IsEmpty() &&
          cook.ErrorText().Contains("NoSuchProfile"));

    // 게임에서만 켜진 플러그인의 콘텐츠는 배치에 없다.
    REQUIRE(disk.WritePlugin("Project", "Rain", true));
    REQUIRE(
        disk.WriteProject("{ \"name\": \"Rain\", \"enabled\": true, \"targets\": [\"Game\"] }"));
    REQUIRE(MountProjectPlugins(disk.layout, error));
    CHECK(disk.layout.FindMount("rain") == AssetMount::None);
    auto gameOnly = cook.Collect(disk.layout, "Windows");
    CHECK(!gameOnly && gameOnly.Error() == ErrorCode::InvalidArgument);
    CHECK(cook.ErrorText().Contains("Rain.rocksplugin") &&
          cook.ErrorText().Contains("enable it for the Editor target"));
    // Content가 없으면 쿠킹할 것이 없으니 된다. 게임 기능은 데이터 에셋이 있어야 하므로 오류다.
    REQUIRE(disk.WritePlugin("Project", "Mist", false));
    REQUIRE(
        disk.WriteProject("{ \"name\": \"Mist\", \"enabled\": true, \"targets\": [\"Game\"] }"));
    REQUIRE(MountProjectPlugins(disk.layout, error));
    CHECK(cook.Collect(disk.layout, "Windows") && cook.Disabled().IsEmpty());
    REQUIRE(disk.WritePlugin("Project", "Mist", false,
                             ", \"gameFeature\": { \"initialState\": \"Registered\" }"));
    REQUIRE(disk.WriteProject("{ \"name\": \"Mist\", \"enabled\": true }"));
    REQUIRE(MountProjectPlugins(disk.layout, error));
    auto feature = cook.Collect(disk.layout, "Windows");
    CHECK(!feature && feature.Error() == ErrorCode::InvalidArgument &&
          cook.ErrorText().Contains("/Mist/Mist"));
}

// 색인(4.8절 6): 모든 플러그인 마운트를 훑고 조회·목록·한 파일 갱신이 그 마운트만 본다. 마운트를
// 넘는 같은 id는 DuplicateAssetId이고 진단 줄은 마운트의 표시 폴더로 시작한다.
TEST(AssetIndex_ScansPluginMounts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PluginEditScene scene(env, "plugin-index");
    REQUIRE(scene.ready);
    REQUIRE(scene.Put("/Game/Hero", sources.hero));
    REQUIRE(scene.Put("/Engine/Derived", sources.derived));
    REQUIRE(scene.Put("/Fishing/Rods/Leaf", sources.leaf));
    REQUIRE(scene.Put("/Water/Base", sources.base));
    AssetIndex index(env.allocator, scene.layout);
    REQUIRE(index.Rebuild(scene.files, PluginReadOptions()));
    CHECK(index.Count() == 4 && index.Diagnostics().IsEmpty());
    auto leafPath = scene.layout.ParsePath("/FISHING/rods/leaf");
    REQUIRE(leafPath);
    auto leaf = index.FindByPath(leafPath.Value());
    REQUIRE(leaf);
    CHECK(leaf.Value()->id == FixedId(LeafId) && leaf.Value()->mount == FishingMount &&
          leaf.Value()->path.View() == "/Fishing/Rods/Leaf" &&
          leaf.Value()->fileName.View() == "Rods/Leaf.rasset");

    struct Listing {
        const char* directory;
        usize count;
    };
    const Listing listings[] = {{"", 4},       {"/Fishing", 1}, {"/fishing/Rods", 1},
                                {"/Water", 1}, {"/Racing", 0},  {"/Game", 1}};
    for (const Listing& item : listings) {
        Array<const AssetIndexEntry*> listed(env.allocator);
        REQUIRE(index.ListUnder(item.directory, true, listed));
        CHECK(listed.Size() == item.count);
    }

    Array<const AssetIndexEntry*> none(env.allocator);
    CHECK(index.ListUnder("/Nowhere", true, none).Error() == ErrorCode::InvalidArgument);

    // 한 파일 갱신은 그 마운트의 파일이다.
    REQUIRE(scene.Put("/Racing/Villain", sources.villain));
    REQUIRE(index.Refresh(scene.files, RacingMount, "Villain.rasset", PluginReadOptions()));
    CHECK(index.Count() == 5 && scene.Matches(env, index));

    // 마운트를 넘는 같은 id.
    REQUIRE(scene.Put("/Racing/LeafCopy", sources.leaf));
    REQUIRE(index.Rebuild(scene.files, PluginReadOptions()));
    bool found = false;
    for (const AssetIndexDiagnostic& diagnostic : index.Diagnostics()) {
        StringBuilder<256> line(env.allocator);
        REQUIRE(AppendAssetIndexDiagnosticLine(line, scene.layout, diagnostic));
        CHECK(diagnostic.code == AssetDiagnosticCode::DuplicateAssetId);
        found = found || (line.View().StartsWith(
                              "DuplicateAssetId: Plugins/Fishing/Content/Rods/Leaf.rasset: ") &&
                          line.View().Contains("'Plugins/Racing/Content/LeafCopy.rasset'"));
    }

    CHECK(found);
}

// 색인 캐시(4.8절 6): 캐시 키는 마운트의 (이름, 절대 경로) 전부다. 플러그인을 끄거나 옮기거나
// 이름을 바꾸면 캐시가 맞지 않아 다시 훑고, 같은 목록이면 그대로 읽는다(플러그인 항목 포함).
TEST(AssetIndexCache_PluginSetChangeRescans) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PluginEditScene scene(env, "plugin-index-cache");
    REQUIRE(scene.ready);
    REQUIRE(scene.Put("/Game/Hero", sources.hero));
    REQUIRE(scene.Put("/Fishing/Leaf", sources.leaf));
    AssetIndex index(env.allocator, scene.layout);
    REQUIRE(index.Rebuild(scene.files, PluginReadOptions()));
    REQUIRE(scene.files.AddDirectory("Intermediate"));
    REQUIRE(
        WriteAssetIndexCache(scene.files, scene.layout, scene.lock, index, PluginReadOptions()));
    AssetIndexCache cache(env.allocator);
    const auto loads = [&](const ProjectLayout& layout) noexcept {
        auto loaded = cache.Load(scene.files, layout, PluginReadOptions());
        CHECK(loaded);
        return loaded && loaded.Value();
    };
    CHECK(loads(scene.layout) && cache.Count() == 2);
    bool fishing = false;
    for (usize at = 0; at < cache.Count(); ++at) {
        fishing = fishing || (cache.At(at).mount == FishingMount &&
                              cache.At(at).fileName.View() == "Leaf.rasset");
    }

    CHECK(fishing);

    auto fishingFolder = TryFormat(env.allocator, "{}/Plugins/Fishing", scene.layout.Root());
    auto movedFolder = TryFormat(env.allocator, "{}/Plugins/Sea/Fishing", scene.layout.Root());
    REQUIRE(fishingFolder && movedFolder);
    const PluginMountDesc one[] = {{.name = "Fishing", .directory = fishingFolder.Value().View()}};
    const PluginMountDesc moved[] = {{.name = "Fishing", .directory = movedFolder.Value().View()}};
    const PluginMountDesc renamed[] = {
        {.name = "Angling", .directory = fishingFolder.Value().View()}};
    const Span<const PluginMountDesc> sets[] = {{}, one, moved, renamed};
    for (const Span<const PluginMountDesc> set : sets) {
        ProjectLayout other(env.allocator);
        REQUIRE(other.Initialize(scene.layout.Root(), scene.layout.EngineDirectory()));
        REQUIRE(other.SetPlugins(set));
        CHECK(!loads(other));
    }

    // 참조 규칙만 바뀐 같은 목록은 같은 키다(색인은 그대로다).
    ProjectLayout same(env.allocator);
    REQUIRE(same.Initialize(scene.layout.Root(), scene.layout.EngineDirectory()));
    REQUIRE(MountScenePlugins(same));
    CHECK(loads(same) && cache.Count() == 2);
}

} // namespace plugin_mount_tests_file
