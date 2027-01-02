#include "../../../../../../Source/Developer/ShaderCompiler/Tests/ShaderManagerTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Platform/Process.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <ShaderCompiler/ShaderCompileOptions.h>
#include <ShaderCore/ShaderLibraryContents.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>
#include <TestSupport/Test.h>
#include <TextureGraphGpu/TextureGraphShaderTypes.h>
#include <TextureGraphTools/TextureShaderKernel.h>
#include <stdio.h>

// 텍스처 그래프 셰이더의 컴파일 시험이다(Docs/Design/TextureGraph.ko.md 10.7절). 플러그인의 Shaders
// 폴더를 /Plugin/TextureGraph로 연결하고, 셰이더 타입의 퍼뮤테이션을 쿠킹과 같은 열거로 펼쳐 형식
// 정의 전부에 실제 ShaderCompileWorker로 컴파일한다. 경고도 오류다. 이 호스트가 만들 수 없는
// 형식(Windows의 Metal)은 SKIP과 까닭을 찍는다.
namespace texture_graph_shader_compile_tests_file {

using namespace rocks;
using namespace rocks::shader;
using namespace rocks::shader_manager_test;

constexpr char PluginShaderFolder[] = "Engine/Plugins/Editor/TextureGraph/Shaders";
constexpr char PluginShaderRoot[] = "/Plugin/TextureGraph";
constexpr usize DefineValueBytes = 16;

// job 하나의 정의다. 배열이 자라도 옮겨지지 않게 하나씩 따로 둔다.
struct FamilyDefine {
    char value[DefineValueBytes] = {};
    ShaderDefine define;
};

// 형식 하나의 job 구간이다.
struct FormatJobs {
    usize begin = 0;
    usize end = 0;
};

// 이 호스트에서 만들 수 없다는 결과인지다.
bool IsHostUnsupported(const ShaderCompileJobResult& result) noexcept {
    return result.status == ShaderCompileStatus::UnsupportedCapability ||
           result.status == ShaderCompileStatus::ToolError;
}

bool MountPluginShaders(ShaderSourceTree& tree) noexcept {
    char working[ManagerPathBytes];
    usize bytes = 0;
    SHADER_MANAGER_TEST_REQUIRE(platform::GetStandardDirectory(platform::StandardDirectory::Working,
                                                               working, sizeof(working), bytes));
    char folder[ManagerPathBytes + sizeof(PluginShaderFolder)];
    SHADER_MANAGER_TEST_REQUIRE(
        snprintf(folder, sizeof(folder), "%s/%s", working, PluginShaderFolder) > 0);
    SHADER_MANAGER_TEST_REQUIRE(tree.Mount(PluginShaderRoot, StringView(folder)));
    return true;
}

TEST(TextureGraphShaders_CompileInEveryFormat) {
    char worker[ManagerPathBytes];
    if (!WorkerExecutable(worker)) {
        printf("[SKIP] TextureGraphShaders_CompileInEveryFormat: ShaderCompileWorker is not next "
               "to the test executable\n");
        return;
    }

    Fixture fixture;
    REQUIRE(fixture.Make("texturegraph"));
    if (!ToolsReady(worker, fixture)) {
        printf("[SKIP] TextureGraphShaders_CompileInEveryFormat: shader tool store is not "
               "bootstrapped\n");
        return;
    }

    ShaderSourceTree tree(TestAllocator());
    REQUIRE(MountRepositoryEngineShaders(tree));
    REQUIRE(MountPluginShaders(tree));
    KeyEnv env;
    REQUIRE(env.registered);

    Array<UniquePtr<ShaderFormatSnapshot>> snapshots(TestAllocator());
    Array<UniquePtr<FamilyDefine>> defines(TestAllocator());
    Array<ShaderCompileJob> jobs(TestAllocator());
    Array<FormatJobs> formats(TestAllocator());
    for (const StringView id : ShaderFormatIds) {
        auto snapshot = UniquePtr<ShaderFormatSnapshot>::TryMake(TestAllocator(), TestAllocator());
        REQUIRE(snapshot);
        REQUIRE(LoadShaderFormatSnapshot(ShaderFormatDirectory, id, *snapshot.Value()));
        const ShaderFormatSnapshot& format = *snapshot.Value();
        REQUIRE(snapshots.TryPushBack(Move(snapshot.Value())));

        const ShaderFormatFacts facts = MakeShaderFormatFacts(format.definition);
        Array<ShaderLibraryCombination> combinations(TestAllocator());
        REQUIRE(EnumerateShaderLibraryCombinations(texturegraph::TextureGraphShaderTypes(), {},
                                                   facts, ShaderLibraryKind::Engine, false,
                                                   combinations));
        // GPU로 계산하는 장치에서는 노드 분류마다 하나고, 나머지 장치는 CPU로 계산해 셰이더가
        // 없다.
        const bool computes =
            format.definition.stages != 0 &&
            (facts.backend == ShaderBackend::D3D12 || facts.backend == ShaderBackend::Vulkan ||
             facts.backend == ShaderBackend::Metal);
        if (format.definition.stages != 0) {
            CHECK(combinations.Size() ==
                  (computes ? static_cast<usize>(texturegraph::TextureShaderFamilyCount) : 0u));
        }

        FormatJobs range;
        range.begin = jobs.Size();
        for (const ShaderLibraryCombination& combination : combinations) {
            const ShaderTypeDesc& type = *combination.type;
            // 축은 노드 분류 하나이고 0부터 세므로 퍼뮤테이션 번호가 곧 그 값이다.
            REQUIRE(type.permutation.dimensions.Size() == 1);
            auto define = UniquePtr<FamilyDefine>::TryMake(TestAllocator());
            REQUIRE(define);
            FamilyDefine& family = *define.Value();
            REQUIRE(snprintf(family.value, sizeof(family.value), "%u", combination.permutationId) >
                    0);
            family.define =
                ShaderDefine{type.permutation.dimensions[0].defineName, StringView(family.value)};
            REQUIRE(defines.TryPushBack(Move(define.Value())));

            ShaderCompileJob job;
            job.format = &format;
            job.entryPath = type.sourcePath;
            job.entryPoint = type.entryPoint;
            job.stage = type.stage;
            job.defines = Span<const ShaderDefine>(&family.define, 1);
            job.options = DefaultShaderCompileOptions(format.definition);
            job.parameterLayouts = type.parameterLayouts;
            job.requiredFeatures = type.requiredFeatures;
            REQUIRE(jobs.TryPushBack(job));
        }

        range.end = jobs.Size();
        REQUIRE(formats.TryPushBack(range));
    }

    REQUIRE(!jobs.IsEmpty());
    char work[ManagerPathBytes];
    REQUIRE(snprintf(work, sizeof(work), "%s/Work", fixture.Path()) > 0);
    ShaderCompileManagerConfig config;
    config.allocator = &TestAllocator();
    config.tree = &tree;
    config.reflection = env.Reflection();
    config.workerExecutable = StringView(worker);
    config.workRoot = StringView(work);
    ShaderCompileManager manager(config);
    REQUIRE(manager.Start());
    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(manager.Compile(jobs.View(), results));
    REQUIRE(results.Size() == jobs.Size());

    usize compiledFormats = 0;
    for (usize at = 0; at < formats.Size(); ++at) {
        const FormatJobs& range = formats[at];
        const StringView id = ShaderFormatIds[at];
        if (range.begin == range.end) {
            continue;
        }

        usize compiled = 0;
        usize unsupported = 0;
        for (usize index = range.begin; index < range.end; ++index) {
            const ShaderCompileJobResult& result = results[index];
            if (result.status == ShaderCompileStatus::Success) {
                ++compiled;
                continue;
            }

            unsupported += IsHostUnsupported(result) ? 1u : 0u;
            fprintf(stderr, "%.*s family %zu: %s\n%.*s\n", static_cast<int>(id.ByteCount()),
                    id.Data(), index - range.begin, ShaderCompileStatusName(result.status),
                    static_cast<int>(result.diagnostics.ByteCount()), result.diagnostics.Data());
        }

        if (unsupported == range.end - range.begin) {
            printf("[SKIP] TextureGraphShaders_CompileInEveryFormat %.*s: this host cannot build "
                   "the format\n",
                   static_cast<int>(id.ByteCount()), id.Data());
            continue;
        }

        // 일부만 만들 수 없는 것은 소스나 도구의 문제다.
        CHECK(compiled == range.end - range.begin);
        ++compiledFormats;
    }

    CHECK(compiledFormats != 0);
}

} // namespace texture_graph_shader_compile_tests_file
