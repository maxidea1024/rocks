#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "AssetCommandletTestSupport.h"

#include <AssetCommandlets/AssetAliasCommandlet.h>
#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetCommandlets/AssetEditCommandlet.h>
#include <AssetCommandlets/AssetIndexCommandlet.h>
#include <Base/InitializerList.h>
#include <Core/Commandlet/Commandlet.h>
#include <TestSupport/Test.h>

// 에셋 명령의 플러그인 마운트 시험이다(Docs/Design/AssetSystem 4.8절 6·7): 켠 플러그인의 콘텐츠를
// 만들고 옮기고 나열하며, 별칭은 플러그인의 표에 남는다. 엔진은 이 저장소의 것이다.
using namespace rocks;
namespace asset_plugin_mount_command_tests_file {

using namespace rocks::asset_test;
using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

namespace {

using Command = Result<int32> (*)(void* context, Span<const StringView> args,
                                  CommandletOutput& output) noexcept;

constexpr usize MaxArguments = 8;

// Fishing 플러그인을 켠 디스크 프로젝트와 명령 문맥이다.
struct PluginCommands {
    explicit PluginCommands(Allocator& allocator) noexcept
        : allocator(allocator), scene("plugin-mount-commands"), captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeModule = "AssetTestFixtures";
        FixedStringBuilder option{Span<char>(project)};
        const StringView folders[] = {"Content", "Plugins", "Plugins/Fishing",
                                      "Plugins/Fishing/Content"};
        ready = scene.ready && option.TryAppendFormat("--project={}", scene.root.Root()) &&
                WriteDescriptor("{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                                "\"friendlyName\": \"Fishing\", \"enabledByDefault\": true }\n",
                                folders);
        projectOption = option.View();
    }

    bool WriteDescriptor(StringView text, Span<const StringView> folders = {}) noexcept {
        for (const StringView folder : folders) {
            if (!scene.DirectoryExists(folder) && !scene.MakeDirectory(folder)) {
                return false;
            }
        }

        return scene.WriteFile("Plugins/Fishing/Fishing.rocksplugin", text);
    }

    // command를 부른다. 색인·별칭 명령의 문맥은 allocator다. 출력은 captured에 새로 모은다.
    int32 Call(Command command, bool usesSession,
               std::initializer_list<StringView> arguments) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        StringView args[MaxArguments];
        usize count = 0;
        for (const StringView argument : arguments) {
            args[count++] = argument;
        }

        args[count++] = projectOption;
        CommandletOutput output = captured.Output();
        void* const user = usesSession ? static_cast<void*>(&context) : &allocator;
        auto ran = command(user, Span<const StringView>(args, count), output);
        return ran ? ran.Value() : -1;
    }

    int32 Edit(Command command, std::initializer_list<StringView> arguments) noexcept {
        return Call(command, true, arguments);
    }

    int32 Alias(Command command, std::initializer_list<StringView> arguments) noexcept {
        return Call(command, false, arguments);
    }

    bool Printed(StringView text) const noexcept {
        return captured.out.View().Contains(text);
    }

    bool Reported(StringView text) const noexcept {
        return captured.error.View().Contains(text);
    }

    Allocator& allocator;
    CommandScene scene;
    AssetCommandContext context;
    Captured captured;
    char project[1024] = {};
    StringView projectOption;
    bool ready = false;
};

} // namespace

TEST(AssetCommands_PluginMounts) {
    SystemAllocator allocator;
    PluginCommands run(allocator);
    REQUIRE(run.ready);
    CHECK(run.Edit(&RunAssetNewCommand, {"TestAsset", "/fishing/Rod", "value=7"}) == 0);
    CHECK(run.Printed("/Fishing/Rod "));
    CHECK(run.scene.Exists("Plugins/Fishing/Content/Rod.rasset"));
    CHECK(run.Edit(&RunAssetNewCommand, {"TestAsset", "/Game/Reel", "value=8"}) == 0);

    // 목록: 모든 마운트, 이름으로 고른 마운트(대소문자 무시), 플러그인 디렉터리, 타입으로 고른
    // 목록.
    CHECK(run.Edit(&RunAssetListCommand, {}) == 0);
    CHECK(run.Printed("/Game/Reel ") && run.Printed("/Fishing/Rod "));
    CHECK(run.Edit(&RunAssetListCommand, {"--mount=FISHING"}) == 0);
    CHECK(!run.Printed("/Game/") && run.Printed("/Fishing/Rod "));
    CHECK(run.Edit(&RunAssetListCommand, {"--mount=game"}) == 0);
    CHECK(run.Printed("/Game/Reel ") && !run.Printed("/Fishing/"));
    CHECK(run.Edit(&RunAssetListCommand, {"--under=/Fishing"}) == 0);
    CHECK(!run.Printed("/Game/") && run.Printed("/Fishing/Rod "));
    CHECK(run.Edit(&RunAssetListCommand, {"--type=TestAsset", "--mount=Fishing"}) == 0);
    CHECK(!run.Printed("/Game/") && run.Printed("/Fishing/Rod "));

    // 모르는 이름은 사용법 오류이고 있는 이름을 나열한다.
    const Command listing[] = {&RunAssetListCommand, &RunAssetAliasPruneCommand};
    for (const Command command : listing) {
        CHECK(run.Call(command, command == &RunAssetListCommand, {"--mount=Racing"}) == 2);
        CHECK(run.captured.out.IsEmpty());
        CHECK(run.Reported("--mount=Racing: no such content mount (mounts: Game, Engine, "));
        CHECK(run.Reported("Fishing"));
    }

    // 플러그인 안의 이동은 플러그인의 별칭 표에 옛 경로를 남긴다.
    CHECK(run.Edit(&RunAssetMoveCommand, {"/Fishing/Rod", "/Fishing/Tools/Rod"}) == 0);
    CHECK(run.scene.Exists("Plugins/Fishing/Config/AssetAliases.json"));
    CHECK(!run.scene.Exists("Config/AssetAliases.json"));
    CHECK(run.Alias(&RunAssetAliasListCommand, {}) == 0);
    CHECK(run.Printed("/Fishing/Rod ") && run.Printed(" -> /Fishing/Tools/Rod\n"));
    CHECK(run.Alias(&RunAssetAliasPruneCommand, {"--mount=fishing"}) == 0);
    CHECK(run.captured.out.View() == "asset-alias-prune: 0 removed, 0 in use, 1 kept\n");
    CHECK(run.Alias(&RunAssetAliasRemoveCommand, {"/fishing/Rod"}) == 0);
    CHECK(run.Alias(&RunAssetAliasListCommand, {}) == 0);
    CHECK(!run.Printed("/Fishing/Rod "));

    // 프로젝트 소유 마운트끼리는 옮길 수 있다.
    CHECK(run.Edit(&RunAssetMoveCommand, {"/Fishing/Tools/Rod", "/Game/Rod"}) == 0);
    CHECK(run.scene.Exists("Content/Rod.rasset"));
    CHECK(!run.scene.Exists("Plugins/Fishing/Content/Tools/Rod.rasset"));

    // 플러그인을 끄면 마운트가 없다. 틀린 기술자는 플러그인 없이 열지 않고 오류다.
    REQUIRE(run.WriteDescriptor("{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                                "\"friendlyName\": \"Fishing\" }\n"));
    CHECK(run.Edit(&RunAssetNewCommand, {"TestAsset", "/Fishing/Net", "value=1"}) == 1);
    CHECK(run.Reported("/Fishing/Net") && !run.scene.Exists("Plugins/Fishing/Content/Net.rasset"));
    REQUIRE(run.WriteDescriptor("{ \"fileVersion\": 1, "));
    CHECK(run.Edit(&RunAssetListCommand, {}) == 1);
    CHECK(run.captured.out.IsEmpty() && run.Reported("Fishing.rocksplugin"));
}

} // namespace asset_plugin_mount_command_tests_file
