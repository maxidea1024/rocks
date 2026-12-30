#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/Private/ModuleLoaderTestAccess.h>
#include <ModuleLoader/Private/ModuleManifest.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <string.h>

using namespace rocks;

// 붙이기 전 플러그인 대조(Docs/Design/RocksStrata 30.4절 5 ST7b2d)를 검사한다: TryAttachManifest가
// 해석한 프로젝트 manifest의 plugins 이름과 targetPlugins를 manifest 순서로 check에 넘기고, check가
// 거부하면 Incompatible·단계 "Plugins"·check 문구이며 표가 그대로다. 받으면 다음 단계(라이브러리
// 찾기)로 간다. 해석이 실패한 manifest는 check를 부르지 않는다. 실행 파일 manifest plugins 이름
// (ManifestPluginCount·ManifestPluginName)도 본다. 로더는 해석만 한 실행 파일 manifest를 시험
// 접근점으로 받으므로 OS 적재가 없다.
namespace project_manifest_plugin_check_tests_file {

namespace {

constexpr const char* BuildId = "0123456789abcdef0123456789abcdef";
constexpr const char* OtherBuildId = "fedcba9876543210fedcba9876543210";
constexpr const char* Fingerprint =
    "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
constexpr const char* EnginePluginPath =
    "../Plugins/Importers/Gltf/Binaries/Win64/RocksStrata.modules.json";
// check가 기억하는 이름 수의 상한이다.
constexpr usize MaxSeenNames = 4;

const ModuleEntry& CoreEntry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("Core");
    return entry;
}

const ModuleEntry& RunnerEntry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("Runner");
    return entry;
}

// 엔진 플러그인 Gltf 하나를 실은 실행 파일 manifest(행 Core 0·Runner 1, 플러그인 행 Gltf 2)를
// 해석한다(라이브러리를 열지 않는다).
UniquePtr<rocks::detail::ModuleManifestData> ParseExecutable(Allocator& allocator) noexcept {
    auto made = UniquePtr<rocks::detail::ModuleManifestData>::TryMake(allocator, allocator);
    if (!made) {
        return UniquePtr<rocks::detail::ModuleManifestData>();
    }

    char executable[2048];
    snprintf(executable, sizeof(executable),
             "{\"schema\": 4, \"buildId\": \"%s\", \"engineVersion\": \"0.1.0\", "
             "\"toolchainFingerprint\": \"%s\", \"plugins\": [{\"name\": \"Gltf\", "
             "\"manifest\": \"%s\"}], \"modules\": ["
             "{\"name\": \"Core\", \"order\": 0, \"file\": \"Core.dll\", \"size\": 1, "
             "\"dependencies\": [], \"loadingPhase\": \"EarliestPossible\", \"onRequest\": false, "
             "\"host\": false}, "
             "{\"name\": \"Runner\", \"order\": 1, \"file\": \"Runner.exe\", \"size\": 1, "
             "\"dependencies\": [\"Core\"], \"loadingPhase\": \"None\", \"onRequest\": false, "
             "\"host\": true}]}",
             BuildId, Fingerprint, EnginePluginPath);
    char plugin[1024];
    snprintf(plugin, sizeof(plugin),
             "{\"schema\": 4, \"buildId\": \"%s\", \"engineVersion\": \"0.1.0\", "
             "\"toolchainFingerprint\": \"%s\", \"plugins\": [], \"modules\": ["
             "{\"name\": \"Gltf\", \"order\": 2, \"file\": \"Gltf.dll\", \"size\": 1, "
             "\"dependencies\": [\"Core\"], \"loadingPhase\": \"Default\", \"onRequest\": false, "
             "\"host\": false}]}",
             BuildId, Fingerprint);
    const rocks::detail::ModuleManifestText texts[] = {
        {StringView(executable), StringView("D:/Sdk/bin"), StringView()},
        {StringView(plugin), StringView("D:/Sdk/Plugins/Importers/Gltf/Binaries/Win64"),
         StringView("Gltf")},
    };
    ModuleLoadReport report;
    if (!rocks::detail::ParseModuleManifests(
            Span<const rocks::detail::ModuleManifestText>(texts, 2), *made.Value(), report)) {
        return UniquePtr<rocks::detail::ModuleManifestData>();
    }

    return Move(made.Value());
}

// 정적 표(Core·Runner) 로더에 위 실행 파일 manifest를 준다.
UniquePtr<ModuleLoader> MakeLoader(Allocator& allocator) noexcept {
    static constexpr const char* coreDependencies[] = {"Core"};
    static constexpr ModuleTableRow rows[] = {
        {"Core", &CoreEntry, nullptr, 0, LoadingPhase::EarliestPossible, false},
        {"Runner", &RunnerEntry, coreDependencies, 1, LoadingPhase::None, false},
    };
    auto created = ModuleLoader::TryCreate(allocator, ModuleTable(rows, 2));
    UniquePtr<rocks::detail::ModuleManifestData> manifest = ParseExecutable(allocator);
    if (!created || !manifest) {
        return UniquePtr<ModuleLoader>();
    }

    rocks::detail::ModuleLoaderTestAccess::SetManifest(*created.Value(), Move(manifest));
    return Move(created.Value());
}

// 지금 폴더 아래 고유 폴더의 bin/RocksStrata.modules.json에 프로젝트 manifest를 쓴다. 소멸 때 폴더를
// 지운다.
struct ProjectFolder {
    char root[1024]{};
    usize rootBytes = 0;
    char manifest[1100]{};

    bool Write(const char* buildId) noexcept {
        char working[512];
        usize bytes = 0;
        if (!platform::GetStandardDirectory(platform::StandardDirectory::Working, working,
                                            sizeof(working), bytes)) {
            return false;
        }

        const int count = snprintf(root, sizeof(root), "%s/rocks-plugin-check-%llu", working,
                                   static_cast<unsigned long long>(platform::MonotonicTicks()));
        if (count <= 0 || static_cast<usize>(count) >= sizeof(root)) {
            return false;
        }

        rootBytes = static_cast<usize>(count);
        char bin[1100];
        snprintf(bin, sizeof(bin), "%s/bin", root);
        if (!platform::MakeDirectoryTree(platform::PhysicalFileSystem(), bin, strlen(bin))) {
            return false;
        }

        snprintf(manifest, sizeof(manifest), "%s/RocksStrata.modules.json", bin);
        char text[2048];
        snprintf(text, sizeof(text),
                 "{\"schema\": 4, \"buildId\": \"%s\", \"engineVersion\": \"0.1.0\", "
                 "\"toolchainFingerprint\": \"%s\", \"plugins\": [{\"name\": \"Gltf\", "
                 "\"manifest\": \"%s\", \"root\": \"Engine\"}], \"modules\": ["
                 "{\"name\": \"Game\", \"order\": 3, \"file\": \"RocksStrata-Game.dll\", "
                 "\"size\": 1, \"dependencies\": [\"Core\"], \"loadingPhase\": \"Default\", "
                 "\"onRequest\": false, \"host\": false}], \"targetPlugins\": ["
                 "{\"name\": \"Water\", \"enabled\": true}, "
                 "{\"name\": \"Paper2D\", \"enabled\": false}]}",
                 buildId, Fingerprint, EnginePluginPath);
        platform::File file;
        return file.Open(platform::PhysicalFileSystem(), manifest, strlen(manifest),
                         platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(text, strlen(text)).status && file.Close();
    }

    ~ProjectFolder() noexcept {
        if (rootBytes != 0) {
            (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        }
    }
};

// 받은 목록을 기억하고 reason을 돌려주는 check다.
class RecordingCheck final : public ProjectManifestPluginCheck {
public:
    explicit RecordingCheck(StringView reason) noexcept : reason_(reason) {
    }

    StringView Check(const ProjectManifestPlugins& plugins) noexcept override {
        ++calls;
        pluginCount = plugins.plugins.Size();
        targetCount = plugins.targetPluginNames.Size();
        enabledCount = plugins.targetPluginEnabled.Size();
        for (usize index = 0; index < pluginCount && index < MaxSeenNames; ++index) {
            Copy(plugins.plugins[index], pluginNames[index]);
        }

        for (usize index = 0; index < targetCount && index < MaxSeenNames; ++index) {
            Copy(plugins.targetPluginNames[index], targetNames[index]);
            targetEnabled[index] = plugins.targetPluginEnabled[index];
        }

        return reason_;
    }

    usize calls = 0;
    usize pluginCount = 0;
    usize targetCount = 0;
    usize enabledCount = 0;
    char pluginNames[MaxSeenNames][32]{};
    char targetNames[MaxSeenNames][32]{};
    bool targetEnabled[MaxSeenNames]{};

private:
    static void Copy(StringView name, char (&out)[32]) noexcept {
        const usize bytes = name.ByteCount() < sizeof(out) - 1 ? name.ByteCount() : sizeof(out) - 1;
        memcpy(out, name.Data(), bytes);
        out[bytes] = '\0';
    }

    StringView reason_;
};

} // namespace

// 거부: Incompatible·단계 "Plugins"·check 문구, 표는 그대로. check는 manifest 순서의 plugins
// 이름과 targetPlugins(이름·활성)를 한 번 받는다.
TEST(ProjectManifestPluginCheck_RejectionKeepsTheTable) {
    SystemAllocator allocator;
    {
        UniquePtr<ModuleLoader> loader = MakeLoader(allocator);
        REQUIRE(loader);
        ProjectFolder folder;
        REQUIRE(folder.Write(BuildId));

        constexpr StringView reason = "Project plugins differ from the build (only in the build: "
                                      "Water); rebuild the project";
        RecordingCheck check(reason);
        ModuleLoadReport report;
        CHECK(!loader->TryAttachManifest(StringView(folder.manifest), report, &check));
        CHECK(report.code == ModuleLoadCode::Incompatible);
        CHECK(strcmp(report.stage, "Plugins") == 0);
        CHECK(StringView(report.message) == reason);
        CHECK(loader->ModuleCount() == 2 && loader->AttachedModuleCount() == 0);

        REQUIRE(check.calls == 1);
        REQUIRE(check.pluginCount == 1 && check.targetCount == 2 && check.enabledCount == 2);
        CHECK(strcmp(check.pluginNames[0], "Gltf") == 0);
        CHECK(strcmp(check.targetNames[0], "Water") == 0 && check.targetEnabled[0]);
        CHECK(strcmp(check.targetNames[1], "Paper2D") == 0 && !check.targetEnabled[1]);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 받으면 라이브러리 찾기로 간다(여기서는 행 파일이 없어 NotFound·"Lookup"). 해석이 실패한
// manifest(다른 buildId)는 check를 부르지 않고 단계 "Manifest"다.
TEST(ProjectManifestPluginCheck_AcceptanceContinuesAndParseFailureSkipsTheCheck) {
    SystemAllocator allocator;
    {
        UniquePtr<ModuleLoader> loader = MakeLoader(allocator);
        REQUIRE(loader);
        ProjectFolder folder;
        REQUIRE(folder.Write(BuildId));
        RecordingCheck accept{StringView()};
        ModuleLoadReport report;
        CHECK(!loader->TryAttachManifest(StringView(folder.manifest), report, &accept));
        CHECK(accept.calls == 1);
        CHECK(report.code == ModuleLoadCode::NotFound && strcmp(report.stage, "Lookup") == 0);
        CHECK(loader->AttachedModuleCount() == 0);
    }

    {
        UniquePtr<ModuleLoader> loader = MakeLoader(allocator);
        REQUIRE(loader);
        ProjectFolder folder;
        REQUIRE(folder.Write(OtherBuildId));
        RecordingCheck reject("never used");
        ModuleLoadReport report;
        CHECK(!loader->TryAttachManifest(StringView(folder.manifest), report, &reject));
        CHECK(reject.calls == 0);
        CHECK(report.code == ModuleLoadCode::Incompatible && strcmp(report.stage, "Manifest") == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 실행 파일 manifest plugins 이름이다. manifest 없는(정적 표) 로더는 0개다.
TEST(ProjectManifestPluginCheck_ExecutableManifestPluginNames) {
    SystemAllocator allocator;
    {
        UniquePtr<ModuleLoader> loader = MakeLoader(allocator);
        REQUIRE(loader);
        REQUIRE(loader->ManifestPluginCount() == 1);
        CHECK(loader->ManifestPluginName(0) == StringView("Gltf"));

        static constexpr ModuleTableRow rows[] = {
            {"Runner", &RunnerEntry, nullptr, 0, LoadingPhase::None, false},
        };
        auto plain = ModuleLoader::TryCreate(allocator, ModuleTable(rows, 1));
        REQUIRE(plain);
        CHECK(plain.Value()->ManifestPluginCount() == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace project_manifest_plugin_check_tests_file
