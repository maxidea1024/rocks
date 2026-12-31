#include "PluginShaderTestSupport.h"
#include "ShaderEngineFolderTestSupport.h"
#include "ShaderManagerTestSupport.h"

#include <DevelopmentShaderProvider/DevelopmentShaderProvider.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCompiler/DevelopmentShaderStatistics.h>
#include <ShaderCompiler/ShaderCompileCommandlet.h>

// 엔진 플러그인의 셰이더를 실제로 컴파일하는 두 길의 시험이다(Docs/Design/ShaderSystem 16.7절):
// 개발 셰이더 공급자(에디터·개발 게임)와 `shader-compile` 명령. 쿠킹은
// ShaderLibraryCookStageTests가 본다. 워커나 도구 저장소가 없으면 SKIP이다.
namespace rocks::plugin_shader_compile_test {

using namespace rocks::plugin_shader_test;
using namespace rocks::shader_manager_test;

namespace {

constexpr StringView CompileFormatId = "D3D12_SM6";

ROCKS_SHADER_TYPE_NAME(PaintPixelName, "PluginShaderPaint");

constexpr ShaderTypeDesc PaintPixel =
    MakeShaderTypeDesc(PaintPixelName, "/Plugin/Paint/Paint.rsf", "PSMain", ShaderStagePixel,
                       ShaderTypeOwner::EnginePlugin);

// 복사한 엔진 폴더에 플러그인 Paint가 있는 한 벌이다.
struct PluginCompileCase {
    // false면 SKIP(skip에 이유)이거나 준비 실패(실패를 기록했다)다.
    bool Make(const char* tag, const char*& skip) noexcept {
        if (!WorkerExecutable(worker)) {
            skip = "ShaderCompileWorker is not next to the test executable";
            return false;
        }

        SHADER_MANAGER_TEST_REQUIRE(fixture.Make(tag));
        if (!ToolsReady(worker, fixture)) {
            skip = "shader tool store is not bootstrapped (dotnet msbuild Rocks.proj "
                   "/t:ThirdPartyBootstrap)";
            return false;
        }

        SHADER_MANAGER_TEST_REQUIRE(CopyEngineShaders(fixture));
        SHADER_MANAGER_TEST_REQUIRE(WritePaint(fixture, "Editor", PaintRed));
        SHADER_MANAGER_TEST_REQUIRE(fixture.Child("Engine", engine, sizeof(engine)));
        return true;
    }

    Fixture fixture;
    char worker[ManagerPathBytes] = {};
    char engine[ManagerPathBytes] = {};
};

// 플러그인의 타입 하나를 등록한 호스트와 그 공급자다.
struct ProviderBench {
    ProviderBench() noexcept
        : host(TestAllocator()), statistics(TestAllocator()), problem(TestAllocator()) {
    }

    ~ProviderBench() noexcept {
        if (provider) {
            provider->Shutdown();
        }
    }

    bool Start(const PluginCompileCase& test, ModuleTable modules) noexcept {
        const ShaderTypeDesc* const types[] = {&PaintPixel};
        SHADER_MANAGER_TEST_REQUIRE(host.Registry().Register(types));
        SHADER_MANAGER_TEST_REQUIRE(host.Freeze());
        DevelopmentShaderProviderOptions options;
        options.watchSources = false;
        options.modules = modules;
        options.engineDirectory = StringView(test.engine);
        options.materialBundles = &bundles;
        options.shaderStatistics = &statistics;
        auto created = DevelopmentShaderProvider::TryCreate(TestAllocator(), host, options);
        SHADER_MANAGER_TEST_REQUIRE(created);
        provider = Move(created.Value());
        return true;
    }

    // Engine 라이브러리를 한 번 청한다. 만들었으면 true고, 아니면 problem이 까닭이다.
    bool Request() noexcept {
        render::ShaderSetDesc desc;
        desc.allocator = &TestAllocator();
        desc.registry = &host.Registry();
        desc.formatId = CompileFormatId;
        render::ShaderSet set(desc);
        render::ShaderProvisionRequest request;
        request.formatId = CompileFormatId;
        request.registry = &host.Registry();
        if (!provider->RequestLibrary(request, set)) {
            return false;
        }

        (void)problem.TryAssign(set.ProblemDetail());
        return Revision() != 0;
    }

    uint64 Revision() const noexcept {
        return provider->LibraryRevision(CompileFormatId, ShaderLibraryKind::Engine);
    }

    render::EngineShaderHost host;
    DevelopmentMaterialBundleTable bundles;
    DevelopmentShaderStatisticsTable statistics;
    UniquePtr<DevelopmentShaderProvider> provider;
    String problem;
};

// 명령의 출력을 모은다.
struct CommandText {
    CommandText() noexcept : out(TestAllocator()), error(TestAllocator()) {
    }

    static Result<void> Write(void* context, CommandletStream stream, StringView text) noexcept {
        auto& self = *static_cast<CommandText*>(context);
        return (stream == CommandletStream::Output ? self.out : self.error).TryAppend(text);
    }

    // 종료 코드다. 실행하지 못했으면 -1이다.
    int32 Run(ShaderCompileCommandContext& context, Span<const StringView> args) noexcept {
        out.Clear();
        error.Clear();
        CommandletOutput output;
        output.write = &Write;
        output.context = this;
        const auto code = RunShaderCompileCommand(&context, args, output);
        return code ? code.Value() : -1;
    }

    String out;
    String error;
};

} // namespace

TEST(PluginShaders_DevelopmentProviderCompilesAndReloads) {
    PluginCompileCase test;
    const char* skip = nullptr;
    if (!test.Make("pluginprovider", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] PluginShaders_DevelopmentProviderCompilesAndReloads: %s\n", skip);
        }

        return;
    }

    ProviderBench bench;
    REQUIRE(bench.Start(test, PaintModuleTable));
    const bool compiled = bench.Request();
    if (!compiled) {
        fprintf(stderr, "provider problem: %s\n", bench.problem.CStr());
    }

    REQUIRE(compiled);
    CHECK(bench.Revision() == 1);

    // 플러그인의 .rsh를 고치면 그것을 읽는 셰이더를 다시 만든다. 읽지 않는 파일은 상관없다.
    REQUIRE(WriteShader(test.fixture, "Editor", "Paint", "Paint.rsh", PaintGreen));
    const StringView unrelated = "/Plugin/Paint/Other.rsh";
    REQUIRE(bench.provider->NotifySourcesChanged(Span<const StringView>(&unrelated, 1), false));
    CHECK(bench.Revision() == 1);
    const StringView changed = "/Plugin/Paint/Paint.rsh";
    REQUIRE(bench.provider->NotifySourcesChanged(Span<const StringView>(&changed, 1), false));
    CHECK(bench.Revision() == 2);
}

TEST(PluginShaders_DevelopmentProviderReportsPluginProblems) {
    PluginCompileCase test;
    const char* skip = nullptr;
    if (!test.Make("pluginproviderfail", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] PluginShaders_DevelopmentProviderReportsPluginProblems: %s\n", skip);
        }

        return;
    }

    // 꺼진 플러그인의 폴더는 연결하지 않는다.
    {
        ProviderBench bench;
        REQUIRE(bench.Start(test, {}));
        CHECK(!bench.Request());
    }

    REQUIRE(test.fixture.Write("Engine/Plugins/Runtime/Broken/Broken.rocksplugin", "{ broken"));
    {
        ProviderBench bench;
        REQUIRE(bench.Start(test, PaintModuleTable));
        CHECK(!bench.Request());
        CHECK(bench.problem.View().Contains("Broken.rocksplugin", StringComparison::CaseSensitive));
    }
}

// 명령은 이 실행 파일에 모듈이 없는 플러그인의 파일도 경로로 적으면 컴파일한다.
TEST(PluginShaders_CompileCommandMountsThePluginOfThePath) {
    PluginCompileCase test;
    const char* skip = nullptr;
    if (!test.Make("plugincommand", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] PluginShaders_CompileCommandMountsThePluginOfThePath: %s\n", skip);
        }

        return;
    }

    REQUIRE(test.fixture.MakeDirectory("Project"));
    char project[ManagerPathBytes + 16];
    snprintf(project, sizeof(project), "--project=%s/Project", test.fixture.Path());
    ShaderCompileCommandContext context;
    context.allocator = &TestAllocator();
    context.engineDirectory = StringView(test.engine);
    context.workerExecutable = StringView(test.worker);
    CommandText command;
    const StringView paint[] = {StringView(project), "--format=D3D12_SM6", "--no-progress",
                                "/Plugin/Paint/Paint.rsf:PSMain:pixel"};
    const int32 code = command.Run(context, paint);
    if (code != 0) {
        fprintf(stderr, "shader-compile: %s%s\n", command.out.CStr(), command.error.CStr());
    }

    CHECK(code == 0);
    CHECK(command.out.View().Contains("failed 0", StringComparison::CaseSensitive));

    const StringView lost[] = {StringView(project), "--format=D3D12_SM6", "--no-progress",
                               "/Plugin/Lost/Lost.rsf:PSMain:pixel"};
    CHECK(command.Run(context, lost) == 1);
    CHECK(command.error.View().Contains("there is no engine plugin named 'Lost'",
                                        StringComparison::CaseSensitive));
}

} // namespace rocks::plugin_shader_compile_test
