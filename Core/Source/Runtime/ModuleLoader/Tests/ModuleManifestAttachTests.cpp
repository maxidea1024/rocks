#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/Private/ModuleManifest.h>
#include <TestSupport/OsThread.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <string.h>

using namespace rocks;

// 프로젝트 manifest 붙이기(Docs/Design/RocksStrata 30.4절 2 — ModuleLoader::TryAttachManifest)의
// 해석 규칙을 검사한다: 바른 프로젝트 manifest는 기존 표 뒤의 행이 되고 의존이 기존 행 이름을
// 가리킨다. 위반(최상위 일곱 키, targetPlugins 모양·이름·중복, 머리 값 대조, plugins 항목의 root,
// 호스트 행, 기존 최대 order 이하, 기존 행과 같은 이름, 없는 의존)은 Incompatible(단계
// "Manifest")이다. plugins의 엔진 항목은 실행 파일 manifest 목록과 대조만 하고, 프로젝트 항목의
// 플러그인 manifest 행은 붙인 행 규칙을 함께 따른다(ST7a3).
// 로더 수준의 상태 검사(WrongThread·NotSupported)도 본다. 붙인 행을 OS로 싣는 성공 경로는 실제
// 게임 모듈이 필요해 SDK Strata 종단 확인(ST7b1 완료 조건)이 본다.
namespace module_manifest_attach_tests_file {

namespace {

constexpr const char* BuildId = "0123456789abcdef0123456789abcdef";
constexpr const char* OtherBuildId = "fedcba9876543210fedcba9876543210";
constexpr const char* Fingerprint =
    "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
// 실행 파일 manifest 행의 최대 order다(Core 0, Editor 1, Runner 2).
constexpr uint64 BaseMaxOrder = 2;

const ModuleEntry& RunnerEntry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("Runner");
    return entry;
}

// 실행 파일 manifest(엔진 행 둘과 호스트 행)를 base에 해석한다.
bool ParseBase(rocks::detail::ModuleManifestData& base) noexcept {
    char text[2048];
    snprintf(text, sizeof(text),
             "{\"schema\": 4, \"buildId\": \"%s\", \"engineVersion\": \"0.1.0\", "
             "\"toolchainFingerprint\": \"%s\", \"plugins\": [], \"modules\": ["
             "{\"name\": \"Core\", \"order\": 0, \"file\": \"Core.dll\", \"size\": 1, "
             "\"dependencies\": [], \"loadingPhase\": \"EarliestPossible\", \"onRequest\": false, "
             "\"host\": false}, "
             "{\"name\": \"Editor\", \"order\": 1, \"file\": \"Editor.dll\", \"size\": 1, "
             "\"dependencies\": [\"Core\"], \"loadingPhase\": \"Default\", \"onRequest\": false, "
             "\"host\": false}, "
             "{\"name\": \"Runner\", \"order\": 2, \"file\": \"Runner.exe\", \"size\": 1, "
             "\"dependencies\": [\"Editor\"], \"loadingPhase\": \"None\", \"onRequest\": false, "
             "\"host\": true}]}",
             BuildId, Fingerprint);
    ModuleLoadReport report;
    return rocks::detail::ParseModuleManifest(StringView(text), base, report);
}

// 프로젝트 manifest 본문이다. 머리 값·plugins·targetPlugins·rows(JSON 배열 원소들)를 바꿔 쓴다.
// extra는 최상위에 더할 키다(빈 값이면 없음). targetPlugins가 null이면 그 키를 뺀다.
void Project(char* out, usize capacity, const char* rows, const char* targetPlugins = "",
             const char* buildId = BuildId, const char* plugins = "",
             const char* extra = "") noexcept {
    char target[512] = "";
    if (targetPlugins != nullptr) {
        snprintf(target, sizeof(target), ", \"targetPlugins\": [%s]", targetPlugins);
    }

    snprintf(out, capacity,
             "{\"schema\": 4, \"buildId\": \"%s\", \"engineVersion\": \"0.1.0\", "
             "\"toolchainFingerprint\": \"%s\", \"plugins\": [%s], \"modules\": [%s]%s%s}",
             buildId, Fingerprint, plugins, rows, target, extra);
}

// 게임 모듈 행 하나다.
void GameRow(char* out, usize capacity, const char* name, uint64 order, const char* dependencies,
             bool host = false) noexcept {
    snprintf(out, capacity,
             "{\"name\": \"%s\", \"order\": %llu, \"file\": \"RocksStrata-%s.dll\", \"size\": 1, "
             "\"dependencies\": [%s], \"loadingPhase\": \"Default\", \"onRequest\": false, "
             "\"host\": %s}",
             name, static_cast<unsigned long long>(order), name, dependencies,
             host ? "true" : "false");
}

bool Attach(const char* text, const rocks::detail::ModuleManifestData& base,
            rocks::detail::ModuleManifestData& data, ModuleLoadReport& report) noexcept {
    const rocks::detail::ModuleManifestText manifest{StringView(text), StringView("D:/Game/bin"),
                                                     StringView()};
    return rocks::detail::ParseModuleManifests(
        Span<const rocks::detail::ModuleManifestText>(&manifest, 1), data, report, &base);
}

// 엔진 플러그인 Gltf와 프로젝트 플러그인 Water의 manifest 상대 경로·플러그인 manifest 폴더다(30.4절
// 2 — 엔진 항목은 실행 파일 manifest 폴더, 프로젝트 항목은 프로젝트 manifest 폴더 기준).
constexpr const char* EnginePluginPath =
    "../Plugins/Importers/Gltf/Binaries/Win64/RocksStrata.modules.json";
constexpr const char* ProjectPluginPath = "../Plugins/Water/Binaries/Win64/RocksStrata.modules.json";
constexpr const char* ProjectPluginFolder = "D:/Game/Plugins/Water/Binaries/Win64";

// 플러그인 manifest 본문이다(키 여섯 — extra는 최상위에 더할 키).
void PluginManifest(char* out, usize capacity, const char* rows, const char* buildId = BuildId,
                    const char* extra = "") noexcept {
    snprintf(out, capacity,
             "{\"schema\": 4, \"buildId\": \"%s\", \"engineVersion\": \"0.1.0\", "
             "\"toolchainFingerprint\": \"%s\", \"plugins\": [], \"modules\": [%s]%s}",
             buildId, Fingerprint, rows, extra);
}

// 엔진 플러그인 Gltf 하나를 실은 실행 파일 manifest(행 Core 0·Runner 1, 플러그인 행 Gltf 2)를
// base에 해석한다.
bool ParseBaseWithEnginePlugin(rocks::detail::ModuleManifestData& base) noexcept {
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
    char row[512];
    GameRow(row, sizeof(row), "Gltf", BaseMaxOrder, "\"Core\"");
    char plugin[2048];
    PluginManifest(plugin, sizeof(plugin), row);
    const rocks::detail::ModuleManifestText texts[] = {
        {StringView(executable), StringView("D:/Sdk/bin"), StringView()},
        {StringView(plugin), StringView("D:/Sdk/Plugins/Importers/Gltf/Binaries/Win64"),
         StringView("Gltf")},
    };
    ModuleLoadReport report;
    return rocks::detail::ParseModuleManifests(
        Span<const rocks::detail::ModuleManifestText>(texts, 2), base, report);
}

// 프로젝트 manifest와 그 프로젝트 플러그인 Water manifest를 base에 붙여 해석한다.
bool AttachWithPlugin(const char* project, const char* plugin,
                      const rocks::detail::ModuleManifestData& base,
                      rocks::detail::ModuleManifestData& data, ModuleLoadReport& report) noexcept {
    const rocks::detail::ModuleManifestText texts[] = {
        {StringView(project), StringView("D:/Game/bin"), StringView()},
        {StringView(plugin), StringView(ProjectPluginFolder), StringView("Water")},
    };
    return rocks::detail::ParseModuleManifests(
        Span<const rocks::detail::ModuleManifestText>(texts, 2), data, report, &base);
}

// 엔진 항목 Gltf와 프로젝트 항목 Water를 실은 plugins 목록이다.
void EngineAndProjectPlugins(char* out, usize capacity,
                             const char* enginePath = EnginePluginPath) noexcept {
    snprintf(out, capacity,
             "{\"name\": \"Gltf\", \"manifest\": \"%s\", \"root\": \"Engine\"}, "
             "{\"name\": \"Water\", \"manifest\": \"%s\", \"root\": \"Project\"}",
             enginePath, ProjectPluginPath);
}

} // namespace

// 바른 프로젝트 manifest: 행은 order 순서이고 의존은 기존 행(엔진 모듈) 이름 포인터나 앞선 붙인
// 행을 가리킨다. 기존 표의 머리 값·최대 order가 남는다.
TEST(ModuleManifestAttach_ParsesProjectRowsAfterTheBase) {
    SystemAllocator allocator;
    {
        rocks::detail::ModuleManifestData base(allocator);
        REQUIRE(ParseBase(base));
        CHECK(base.maxOrder == BaseMaxOrder);
        CHECK(StringView(base.buildId.Data(), base.buildId.Size()) == StringView(BuildId));

        char game[512];
        char tools[512];
        GameRow(game, sizeof(game), "Game", BaseMaxOrder + 1, "\"Core\", \"Editor\"");
        GameRow(tools, sizeof(tools), "GameTools", BaseMaxOrder + 2, "\"Game\", \"Core\"");
        char rows[1024];
        snprintf(rows, sizeof(rows), "%s, %s", game, tools);
        char text[4096];
        Project(text, sizeof(text), rows,
                "{\"name\": \"Water\", \"enabled\": true}, "
                "{\"name\": \"Paper2D\", \"enabled\": false}");
        rocks::detail::ModuleManifestData data(allocator);
        ModuleLoadReport report;
        REQUIRE(Attach(text, base, data, report));
        REQUIRE(data.rows.Size() == 2);
        CHECK(strcmp(data.rows[0].name, "Game") == 0 && data.rows[0].dependencyCount == 2);
        CHECK(data.rows[0].dependencies[0] == base.rows[0].name);
        CHECK(data.rows[0].dependencies[1] == base.rows[1].name);
        CHECK(data.rows[1].dependencies[0] == data.rows[0].name &&
              data.rows[1].dependencies[1] == base.rows[0].name);
        CHECK(strcmp(data.directories[0], "D:/Game/bin") == 0 && data.plugins[0] == nullptr);
        CHECK(!data.host[0] && !data.host[1]);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 위반은 모두 Incompatible(단계 "Manifest")이고 문구가 그 이유를 말한다.
TEST(ModuleManifestAttach_RejectsProjectManifestViolations) {
    SystemAllocator allocator;
    rocks::detail::ModuleManifestData base(allocator);
    REQUIRE(ParseBase(base));
    char game[512];
    GameRow(game, sizeof(game), "Game", BaseMaxOrder + 1, "\"Core\"");

    struct Case {
        char text[4096];
        const char* reason;
    };
    static Case cases[20];
    usize count = 0;
    auto add = [&](const char* reason) -> char* {
        cases[count].reason = reason;
        return cases[count++].text;
    };
    constexpr usize TextBytes = sizeof(cases[0].text);

    // 최상위 키: targetPlugins 없음(실행 파일 manifest 모양), 키 더함.
    Project(add("exactly the keys schema, buildId, engineVersion, toolchainFingerprint, plugins, "
                "modules and targetPlugins"),
            TextBytes, game, nullptr);
    Project(add("modules and targetPlugins"), TextBytes, game, "", BuildId, "", ", \"extra\": 1");
    // targetPlugins 모양·이름·중복.
    Project(add("targetPlugins[0] must be an object"), TextBytes, game, "\"Water\"");
    Project(add("targetPlugins[0] must be an object"), TextBytes, game, "{\"name\": \"Water\"}");
    Project(add("targetPlugins[0] must be an object"), TextBytes, game,
            "{\"name\": \"Water\", \"enabled\": 1}");
    Project(add("targetPlugins[0] name '1Water' is not a C identifier"), TextBytes, game,
            "{\"name\": \"1Water\", \"enabled\": true}");
    Project(add("lists target plugin Water twice"), TextBytes, game,
            "{\"name\": \"Water\", \"enabled\": true}, {\"name\": \"Water\", \"enabled\": false}");
    // 머리 값은 실행 파일 manifest와 같다.
    Project(add("buildId 'fedcba9876543210fedcba9876543210' differs from the executable manifest"),
            TextBytes, game, "", OtherBuildId);
    // plugins 항목: root가 없거나 틀림, 실행 파일 manifest가 싣지 않은 엔진 플러그인, 읽지 않은
    // 프로젝트 플러그인 manifest.
    Project(add("plugins[0] root must be Engine or Project"), TextBytes, game, "", BuildId,
            "{\"name\": \"Water\", \"manifest\": \"../Plugins/Water/Binaries/Win64/F.json\"}");
    Project(add("plugins[0] root must be Engine or Project"), TextBytes, game, "", BuildId,
            "{\"name\": \"Water\", \"manifest\": \"../Plugins/Water/Binaries/Win64/F.json\", "
            "\"root\": \"Sdk\"}");
    Project(add("engine plugin plugins[0] is not loaded by the executable manifest"), TextBytes,
            game, "", BuildId,
            "{\"name\": \"Water\", \"manifest\": \"../Plugins/Water/Binaries/Win64/F.json\", "
            "\"root\": \"Engine\"}");
    Project(add("lists 1 plugin manifests but 0 were read"), TextBytes, game, "", BuildId,
            "{\"name\": \"Water\", \"manifest\": \"../Plugins/Water/Binaries/Win64/F.json\", "
            "\"root\": \"Project\"}");
    // 행: 호스트 행, 기존 최대 order 이하, 기존 이름, 없는 의존.
    char row[512];
    GameRow(row, sizeof(row), "Game", BaseMaxOrder + 1, "\"Core\"", true);
    Project(add("must not have a host row (Game)"), TextBytes, row);
    GameRow(row, sizeof(row), "Game", BaseMaxOrder, "\"Core\"");
    Project(add("order 2 must be greater than the executable manifest's largest order 2"),
            TextBytes, row);
    GameRow(row, sizeof(row), "Editor", BaseMaxOrder + 1, "\"Core\"");
    Project(add("module Editor has the same name as an executable manifest module"), TextBytes,
            row);
    GameRow(row, sizeof(row), "Game", BaseMaxOrder + 1, "\"Physics\"");
    Project(add("dependency #0 must name an earlier module"), TextBytes, row);

    for (usize index = 0; index < count; ++index) {
        rocks::detail::ModuleManifestData data(allocator);
        ModuleLoadReport report;
        const bool parsed = Attach(cases[index].text, base, data, report);
        const bool reason = strstr(report.message, cases[index].reason) != nullptr;
        CHECK(!parsed);
        CHECK(report.code == ModuleLoadCode::Incompatible);
        CHECK(strcmp(report.stage, "Manifest") == 0);
        CHECK(reason);
        if (parsed || !reason) {
            printf("project manifest #%llu (expected '%s'): %s -> %s\n",
                   static_cast<unsigned long long>(index), cases[index].reason, cases[index].text,
                   report.message);
        }
    }
}

// 엔진 항목은 실행 파일 manifest가 실은 플러그인을 가리키기만 하고 행을 더하지 않는다. 프로젝트
// 항목의 플러그인 manifest 행은 붙인 행이 되고 그 폴더·플러그인 이름을 가진다(30.4절 2).
TEST(ModuleManifestAttach_ProjectPluginRowsAndEngineEntries) {
    SystemAllocator allocator;
    {
        rocks::detail::ModuleManifestData base(allocator);
        REQUIRE(ParseBaseWithEnginePlugin(base));
        REQUIRE(base.rows.Size() == 3 && base.maxOrder == BaseMaxOrder);
        REQUIRE(base.listed.Count() == 1);
        CHECK(base.listed.Name(0) == StringView("Gltf") && !base.listed.IsEngine(0));

        char plugins[1024];
        EngineAndProjectPlugins(plugins, sizeof(plugins));
        char game[512];
        GameRow(game, sizeof(game), "Game", BaseMaxOrder + 1, "\"Core\", \"Gltf\"");
        char project[4096];
        Project(project, sizeof(project), game, "", BuildId, plugins);
        char water[512];
        GameRow(water, sizeof(water), "WaterRuntime", BaseMaxOrder + 2, "\"Game\"");
        char plugin[2048];
        PluginManifest(plugin, sizeof(plugin), water);

        rocks::detail::ModuleManifestData data(allocator);
        ModuleLoadReport report;
        REQUIRE(AttachWithPlugin(project, plugin, base, data, report));
        REQUIRE(data.rows.Size() == 2);
        CHECK(strcmp(data.rows[0].name, "Game") == 0 && data.plugins[0] == nullptr);
        CHECK(data.rows[0].dependencies[1] == base.rows[2].name);
        CHECK(strcmp(data.rows[1].name, "WaterRuntime") == 0);
        CHECK(data.rows[1].dependencies[0] == data.rows[0].name);
        CHECK(strcmp(data.plugins[1], "Water") == 0 &&
              strcmp(data.directories[1], ProjectPluginFolder) == 0);
        REQUIRE(data.listed.Count() == 2);
        CHECK(data.listed.IsEngine(0) && !data.listed.IsEngine(1));
        CHECK(data.listed.Path(1) == StringView(ProjectPluginPath));

        // 로더가 읽을 목록(프로젝트 manifest 규칙)도 같은 root 구분이다.
        rocks::detail::ModuleManifestPlugins listed(allocator);
        REQUIRE(rocks::detail::ListModuleManifestPlugins(StringView(project),
                                                         "RocksStrata.modules.json", listed,
                                                         report, true));
        CHECK(listed.Count() == 2 && listed.IsEngine(0) && !listed.IsEngine(1));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 프로젝트 플러그인 manifest의 위반과 엔진 항목 경로 불일치는 Incompatible이다. 플러그인 manifest의
// 실패면 requested가 플러그인 이름이다.
TEST(ModuleManifestAttach_RejectsProjectPluginViolations) {
    SystemAllocator allocator;
    rocks::detail::ModuleManifestData base(allocator);
    REQUIRE(ParseBaseWithEnginePlugin(base));
    char plugins[1024];
    EngineAndProjectPlugins(plugins, sizeof(plugins));
    char game[512];
    GameRow(game, sizeof(game), "Game", BaseMaxOrder + 1, "\"Core\"");
    char project[4096];
    Project(project, sizeof(project), game, "", BuildId, plugins);

    struct Case {
        char project[4096];
        char plugin[2048];
        const char* reason;
        bool pluginFailure;
    };
    static Case cases[8];
    usize count = 0;
    auto add = [&](const char* reason, bool pluginFailure) -> Case& {
        Case& added = cases[count++];
        added.reason = reason;
        added.pluginFailure = pluginFailure;
        snprintf(added.project, sizeof(added.project), "%s", project);
        return added;
    };
    char row[512];
    GameRow(row, sizeof(row), "WaterRuntime", BaseMaxOrder + 2, "\"Game\"");
    // 머리 값이 다른 빌드, targetPlugins 키(플러그인 manifest는 키 여섯), 호스트 행.
    Case& otherBuild = add("Plugin manifest Water buildId", true);
    PluginManifest(otherBuild.plugin, sizeof(otherBuild.plugin), row, OtherBuildId);
    Case& targetKey = add("plugins and modules", true);
    PluginManifest(targetKey.plugin, sizeof(targetKey.plugin), row, BuildId,
                   ", \"targetPlugins\": []");
    char hostRow[512];
    GameRow(hostRow, sizeof(hostRow), "WaterRuntime", BaseMaxOrder + 2, "\"Game\"", true);
    Case& host = add("Plugin manifest Water must not have a host row", true);
    PluginManifest(host.plugin, sizeof(host.plugin), hostRow);
    // 기존 최대 order 이하, 기존 행 이름.
    char lowRow[512];
    GameRow(lowRow, sizeof(lowRow), "WaterRuntime", BaseMaxOrder, "\"Core\"");
    Case& low = add("must be greater than the executable manifest's largest order", true);
    PluginManifest(low.plugin, sizeof(low.plugin), lowRow);
    char sameRow[512];
    GameRow(sameRow, sizeof(sameRow), "Gltf", BaseMaxOrder + 2, "\"Core\"");
    Case& same = add("module Gltf has the same name as an executable manifest module", true);
    PluginManifest(same.plugin, sizeof(same.plugin), sameRow);
    // 엔진 항목의 경로가 실행 파일 manifest 항목과 다르다.
    Case& path = add("engine plugin plugins[0] is not loaded by the executable manifest", false);
    char movedPlugins[1024];
    EngineAndProjectPlugins(movedPlugins, sizeof(movedPlugins),
                            "../Plugins/Gltf/Binaries/Win64/RocksStrata.modules.json");
    Project(path.project, sizeof(path.project), game, "", BuildId, movedPlugins);
    PluginManifest(path.plugin, sizeof(path.plugin), row);

    for (usize index = 0; index < count; ++index) {
        rocks::detail::ModuleManifestData data(allocator);
        ModuleLoadReport report;
        const bool parsed =
            AttachWithPlugin(cases[index].project, cases[index].plugin, base, data, report);
        const bool reason = strstr(report.message, cases[index].reason) != nullptr;
        CHECK(!parsed);
        CHECK(report.code == ModuleLoadCode::Incompatible);
        CHECK(reason);
        CHECK(!cases[index].pluginFailure || strcmp(report.requested, "Water") == 0);
        if (parsed || !reason) {
            printf("project plugin case #%llu (expected '%s'): %s\n",
                   static_cast<unsigned long long>(index), cases[index].reason, report.message);
        }
    }
}

// 목록 읽기: 프로젝트 manifest 항목은 root를 더한 키 셋이고 값은 Engine·Project다. 실행 파일
// manifest 항목의 root는 모르는 키다.
TEST(ModuleManifestAttach_ListRequiresRootOnlyInProjectManifests) {
    SystemAllocator allocator;
    {
        char game[512];
        GameRow(game, sizeof(game), "Game", BaseMaxOrder + 1, "\"Core\"");
        struct Case {
            const char* plugins;
            bool project;
            const char* reason;
        };
        const Case cases[] = {
            {"{\"name\": \"Water\", \"manifest\": "
             "\"../Plugins/Water/Binaries/Win64/RocksStrata.modules.json\"}",
             true, "exactly the string keys name, manifest and root"},
            {"{\"name\": \"Water\", \"manifest\": "
             "\"../Plugins/Water/Binaries/Win64/RocksStrata.modules.json\", \"root\": \"Sdk\"}",
             true, "root must be Engine or Project"},
            {"{\"name\": \"Water\", \"manifest\": "
             "\"../Plugins/Water/Binaries/Win64/RocksStrata.modules.json\", \"root\": 1}",
             true, "root must be Engine or Project"},
            {"{\"name\": \"Water\", \"manifest\": "
             "\"../Plugins/Water/Binaries/Win64/RocksStrata.modules.json\", \"root\": "
             "\"Project\"}",
             false, "exactly the string keys name and manifest"},
        };
        for (const Case& item : cases) {
            char text[4096];
            Project(text, sizeof(text), game, item.project ? "" : nullptr, BuildId, item.plugins);
            rocks::detail::ModuleManifestPlugins listed(allocator);
            ModuleLoadReport report;
            const bool parsed = rocks::detail::ListModuleManifestPlugins(
                StringView(text), "RocksStrata.modules.json", listed, report, item.project);
            const bool reason = strstr(report.message, item.reason) != nullptr;
            CHECK(!parsed && reason);
            if (parsed || !reason) {
                printf("list case (expected '%s'): %s\n", item.reason, report.message);
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 실행 파일 manifest에 targetPlugins가 있으면 오류다(프로젝트 manifest만 받는다 — 30.4절 3).
TEST(ModuleManifestAttach_ExecutableManifestRejectsTargetPlugins) {
    SystemAllocator allocator;
    {
        char game[512];
        GameRow(game, sizeof(game), "Game", 0, "");
        char text[4096];
        Project(text, sizeof(text), game);
        rocks::detail::ModuleManifestData data(allocator);
        ModuleLoadReport report;
        CHECK(!rocks::detail::ParseModuleManifest(StringView(text), data, report));
        CHECK(strstr(report.message, "plugins and modules") != nullptr);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 로더 상태: 정적 표 로더(TryCreate — Monolithic)는 NotSupported이고, 로더 스레드가 아니면
// WrongThread다. 둘 다 표를 바꾸지 않는다(단계 "Attach").
TEST(ModuleManifestAttach_LoaderRefusesWithoutManifestOrOffThread) {
    SystemAllocator allocator;
    {
        static constexpr ModuleTableRow rows[] = {
            {"Runner", &RunnerEntry, nullptr, 0, LoadingPhase::None, false},
        };
        auto created = ModuleLoader::TryCreate(allocator, ModuleTable(rows, 1));
        REQUIRE(created);
        ModuleLoader& loader = *created.Value();

        ModuleLoadReport report;
        CHECK(!loader.TryAttachManifest("D:/Game/out/bin/RocksStrata.modules.json", report));
        CHECK(report.code == ModuleLoadCode::NotSupported && strcmp(report.stage, "Attach") == 0);
        CHECK(strcmp(report.requested, "RocksStrata.modules.json") == 0);
        CHECK(loader.ModuleCount() == 1 && loader.AttachedModuleCount() == 0);

        struct OffThread {
            ModuleLoader* loader;
            ModuleLoadReport report;
            bool attached = true;
        } off{.loader = &loader, .report = {}, .attached = true};
        REQUIRE(rocks::test::RunOnOsThread(
            [](void* context) noexcept {
                auto& state = *static_cast<OffThread*>(context);
                state.attached = state.loader->TryAttachManifest(
                    "D:/Game/out/bin/RocksStrata.modules.json", state.report);
            },
            &off));
        CHECK(!off.attached && off.report.code == ModuleLoadCode::WrongThread);
        CHECK(strcmp(ModuleLoadCodeName(ModuleLoadCode::InvalidState), "InvalidState") == 0);
        CHECK(strcmp(ModuleLoadCodeName(ModuleLoadCode::NotSupported), "NotSupported") == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace module_manifest_attach_tests_file
