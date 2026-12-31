#include "PluginShaderTestSupport.h"

#include <ShaderCompiler/PluginShaderSources.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 엔진 플러그인의 셰이더 폴더 연결 시험이다(Docs/Design/ShaderSystem 16.9절 SSD117·SSD118): 켜진
// 것과 기대는 것만 연결하고, 폴더가 없으면 건너뛰며, 어긋나면 이유와 함께 실패한다. 원문만 읽으므로
// 워커와 도구 저장소가 필요 없다.
namespace rocks::plugin_shader_sources_test {

using namespace rocks::plugin_shader_test;

namespace {

constexpr ModuleTableRow BrushModuleTable[] = {{.name = "Core"}, {.name = "BrushEditor"}};

// 켜질 수 있는 플러그인 넷이다.
//   Brush   모듈 BrushEditor·BrushRuntime, Canvas에 기댐, 셰이더 있음
//   Canvas  모듈 없음, 셰이더 있음
//   Plain   모듈 PlainRuntime, 셰이더 폴더 없음
//   Other   모듈 OtherRuntime, 셰이더 있음
struct PluginBench {
    PluginBench() noexcept : problem(TestAllocator()) {
        ready = fixture.Make("plugins") && fixture.Child("Engine", engine, sizeof(engine)) &&
                WritePlugin(fixture, "Editor", "Brush",
                            "{\"name\": \"BrushRuntime\", \"type\": \"Runtime\"}, {\"name\": "
                            "\"BrushEditor\", \"type\": \"Editor\"}",
                            "{\"name\": \"Canvas\", \"enabled\": true}") &&
                WriteShader(fixture, "Editor", "Brush", "Brush.rsf",
                            "#include \"/Plugin/Canvas/Canvas.rsh\"\nbrush\n") &&
                WritePlugin(fixture, "Runtime", "Canvas") &&
                WriteShader(fixture, "Runtime", "Canvas", "Canvas.rsh", "canvas\n") &&
                WritePlugin(fixture, "Runtime", "Plain",
                            "{\"name\": \"PlainRuntime\", \"type\": \"Runtime\"}") &&
                WritePlugin(fixture, "Runtime", "Other",
                            "{\"name\": \"OtherRuntime\", \"type\": \"Runtime\"}") &&
                WriteShader(fixture, "Runtime", "Other", "Other.rsf", "other\n");
    }

    Result<void> MountBuilt(ShaderSourceTree& tree, ModuleTable modules) noexcept {
        return MountBuiltPluginShaderSources(tree, StringView(engine), modules, problem);
    }

    Result<void> MountPath(ShaderSourceTree& tree, StringView path) noexcept {
        return MountPluginShaderSourcesOf(tree, StringView(engine),
                                          Span<const StringView>(&path, 1), problem);
    }

    bool ProblemHas(StringView part) const noexcept {
        return problem.View().Contains(part, StringComparison::CaseSensitive);
    }

    Fixture fixture;
    char engine[FixturePathBytes] = {};
    String problem;
    bool ready = false;
};

bool Loads(const ShaderSourceTree& tree, StringView path) noexcept {
    Array<uint8> bytes(TestAllocator());
    return static_cast<bool>(tree.Load(path, bytes));
}

} // namespace

TEST(PluginShaderSources_MountsTheEnabledPlugins) {
    PluginBench bench;
    REQUIRE(bench.ready);
    ShaderSourceTree tree(TestAllocator());
    REQUIRE(bench.MountBuilt(tree, BrushModuleTable));
    CHECK(bench.problem.View().IsEmpty());
    REQUIRE(tree.MountCount() == 2);
    CHECK(tree.MountedDirectory(0) == StringView("/Plugin/Brush"));
    CHECK(tree.MountedDirectory(1) == StringView("/Plugin/Canvas"));
    CHECK(Loads(tree, "/Plugin/Brush/Brush.rsf") && Loads(tree, "/Plugin/Canvas/Canvas.rsh"));

    // 꺼진 플러그인의 파일은 없는 루트다.
    Array<uint8> bytes(TestAllocator());
    CHECK(tree.Load("/Plugin/Other/Other.rsf", bytes).code == ShaderSourceError::UnknownMount);

    // 진단의 가상 경로가 실제 파일로 풀린다(SSD119).
    String disk(TestAllocator());
    REQUIRE(tree.ResolveDiskPath("/Plugin/Canvas/Canvas.rsh", disk));
    CHECK(disk.View().EndsWith("/Plugins/Runtime/Canvas/Shaders/Canvas.rsh",
                               StringComparison::CaseSensitive));

    // 셰이더 폴더가 없는 플러그인은 켜져 있어도 연결할 것이 없다.
    const ModuleTableRow plain[] = {{.name = "PlainRuntime"}};
    ShaderSourceTree none(TestAllocator());
    REQUIRE(bench.MountBuilt(none, plain));
    CHECK(none.MountCount() == 0);
    const ModuleTableRow engineOnly[] = {{.name = "Core"}, {.name = "Renderer"}};
    REQUIRE(bench.MountBuilt(none, engineOnly));
    CHECK(none.MountCount() == 0);
}

TEST(PluginShaderSources_MountsThePluginsOfPaths) {
    PluginBench bench;
    REQUIRE(bench.ready);
    // 같은 플러그인을 여러 번 적거나 기대는 플러그인을 따로 적어도 한 번만 연결한다.
    const StringView paths[] = {"/Engine/Private/A.rsf", "/Plugin/Brush/Brush.rsf",
                                "/Project/B.rsf",        "/Plugin/Canvas/Canvas.rsh",
                                "/Plugin/Brush/C.rsf",   "/Plugin/Other/Other.rsf"};
    ShaderSourceTree tree(TestAllocator());
    REQUIRE(MountPluginShaderSourcesOf(tree, StringView(bench.engine), paths, bench.problem));
    CHECK(tree.MountCount() == 3);
    CHECK(Loads(tree, "/Plugin/Brush/Brush.rsf") && Loads(tree, "/Plugin/Canvas/Canvas.rsh") &&
          Loads(tree, "/Plugin/Other/Other.rsf"));

    ShaderSourceTree missing(TestAllocator());
    CHECK(bench.MountPath(missing, "/Plugin/Lost/Lost.rsf").Error() == ErrorCode::NotFound);
    CHECK(bench.ProblemHas("'Lost'") && bench.ProblemHas("/Plugin/Lost/Lost.rsf"));

    // 플러그인의 파일이 아닌 것은 여기서 보지 않는다.
    const StringView others[] = {"/Plugin/Brush", "/PluginBrush/A.rsf", "Plugin/Brush/A.rsf", ""};
    for (const StringView path : others) {
        CHECK(bench.MountPath(missing, path));
    }

    CHECK(missing.MountCount() == 0);
}

// 플러그인을 볼 까닭이 없으면 기술자를 읽지 않는다. 그래서 망가진 기술자도 상관없다.
TEST(PluginShaderSources_ReportsWhyItFailed) {
    PluginBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.fixture.Write("Engine/Plugins/Runtime/Broken/Broken.rocksplugin", "{ broken"));
    ShaderSourceTree tree(TestAllocator());
    REQUIRE(bench.MountBuilt(tree, {}));
    REQUIRE(bench.MountPath(tree, "/Engine/Private/A.rsf"));
    CHECK(tree.MountCount() == 0);
    CHECK(!bench.MountBuilt(tree, BrushModuleTable));
    CHECK(bench.ProblemHas("Broken.rocksplugin"));
    CHECK(!bench.MountPath(tree, "/Plugin/Brush/Brush.rsf"));
    CHECK(bench.ProblemHas("Broken.rocksplugin"));

    // 기대는 플러그인이 없다.
    REQUIRE(RemoveGroup(bench.fixture, "Runtime"));
    CHECK(bench.MountBuilt(tree, BrushModuleTable).Error() == ErrorCode::NotFound);
    CHECK(bench.ProblemHas("depends on a plugin"));
    CHECK(bench.MountPath(tree, "/Plugin/Brush/Brush.rsf").Error() == ErrorCode::NotFound);
    CHECK(tree.MountCount() == 0);

    // 고치면 이어서 되고, 앞의 이유가 남지 않는다.
    REQUIRE(WritePlugin(bench.fixture, "Runtime", "Canvas"));
    REQUIRE(bench.MountBuilt(tree, BrushModuleTable));
    CHECK(tree.MountCount() == 1 && bench.problem.View().IsEmpty());

    // 손으로 연결한 루트와 이름이 겹친다.
    CHECK(bench.MountBuilt(tree, BrushModuleTable).Error() == ErrorCode::AlreadyExists);
    CHECK(bench.ProblemHas("/Plugin/Brush"));

    // Generated는 빌드가 만드는 원문의 자리다.
    REQUIRE(bench.fixture.MakeDirectory("Engine/Plugins/Editor/Brush/Shaders/Generated"));
    ShaderSourceTree generated(TestAllocator());
    CHECK(bench.MountBuilt(generated, BrushModuleTable).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.ProblemHas("/Plugin/Brush"));
}

// 엔진 폴더에 Plugins가 없으면(실행 파일만 복사한 배포) 켜진 플러그인을 찾지 못한다. 실패가 아니라
// 그 셰이더를 컴파일할 때 UnknownMount로 드러난다.
TEST(PluginShaderSources_WorksWithoutAPluginFolder) {
    Fixture fixture;
    REQUIRE(fixture.Make("noplugins") && fixture.MakeDirectory("Engine"));
    char engine[FixturePathBytes];
    REQUIRE(fixture.Child("Engine", engine, sizeof(engine)));
    ShaderSourceTree tree(TestAllocator());
    String problem(TestAllocator());
    REQUIRE(MountBuiltPluginShaderSources(tree, StringView(engine), BrushModuleTable, problem));
    CHECK(tree.MountCount() == 0);
}

TEST(PluginShaderSources_ReportsAllocationFailures) {
    PluginBench bench;
    REQUIRE(bench.ready);
    test::NFailAllocator failing(TestAllocator());
    const StringView path = "/Plugin/Brush/Brush.rsf";
    for (uint32 way = 0; way < 2; ++way) {
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            REQUIRE(attempt < 256);
            ShaderSourceTree tree(failing);
            failing.FailOnAttempt(attempt);
            const auto mounted =
                way == 0 ? bench.MountBuilt(tree, BrushModuleTable) : bench.MountPath(tree, path);
            failing.DisableFailure();
            if (mounted) {
                CHECK(tree.MountCount() == 2);
                break;
            }

            ++failures;
            CHECK(mounted.Error() == ErrorCode::OutOfMemory);
            CHECK(!bench.problem.View().IsEmpty());
        }

        CHECK(failures != 0);
    }
}

} // namespace rocks::plugin_shader_sources_test
