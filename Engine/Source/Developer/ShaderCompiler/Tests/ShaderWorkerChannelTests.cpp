#include "ShaderSourceTestSupport.h"

#include <Core/CancelToken.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <Platform/ProcessEntry.h>
#include <ShaderCompiler/ShaderWorkerChannel.h>
#include <ShaderCompilerCommon/ShaderFormatDefinition.h>
#include <ShaderCompilerCommon/ShaderWorkerProtocol.h>
#include <Base/InitializerList.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 셰이더 워커 채널과 실제 ShaderCompileWorker 시험이다(Docs/Design/ShaderSystem 11.1절
// SC4–SC7, SH1c): 버전·처리기·도구 표·툴체인 불일치의 종료 코드와 진단, 도구 조회,
// D3D12_SM6·VULKAN_SM5 컴파일 (도구 저장소가 없으면 그 부분만 SKIP), hook 없는 워커의 hook 거부,
// 강제 종료 보고(held gate), Crash·Assert 보고와 다음 묶음 성공(대화상자 없음 — 시험이 끝난다),
// 부모 비정상 종료 시 워커와 손자 종료. 워커 실행 파일은 시험 실행 파일 옆에 동반 타깃으로
// 빌드된다(SC14). 없으면 SKIP이다.
using namespace rocks;

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace shader_worker_channel_tests_file {

using namespace rocks::shader;
using namespace rocks::shader_source_test;

namespace {

constexpr usize ChannelPathBytes = 4096;
// 부모 probe가 스스로 끝나는 종료 코드다(정리 없이 끝냄 — ExitProcessWithoutTeardown).
constexpr int ParentDiedExit = 3;
constexpr int ProbeUsageExit = 2;
// 프로세스 종료 기다림의 실패 판정 상한이다(정상 경로는 OS 대기로 바로 끝난다).
constexpr uint32 ExitWaitMilliseconds = 60'000;

constexpr char ComputeSource[] =
    "RWStructuredBuffer<uint> Output;\n"
    "[numthreads(4, 1, 1)]\n"
    "void main(uint3 id : SV_DispatchThreadID) { Output[id.x] = id.x * 2; "
    "}\n";
constexpr char BrokenSource[] = "[numthreads(1, 1, 1)]\nvoid main() { undefined_name_c; }\n";

// 시험 실행 파일 옆의 워커 실행 파일이다. 자식 프로세스가 없는 플랫폼(Android·iOS)은 워커를 띄울 수
// 없으므로 실행 파일이 있어도 false다(Docs/Design/IosPlatform.ko.md 4절).
bool WorkerExecutable(char (&out)[ChannelPathBytes]) noexcept {
    if (!test::ProcessSpawnExpected()) {
        return false;
    }

    usize bytes = 0;
    if (!platform::GetExecutablePath(out, sizeof(out), bytes)) {
        return false;
    }

    while (bytes > 0 && out[bytes - 1] != '/' && out[bytes - 1] != '\\') {
        --bytes;
    }

    for (const char* name : {"ShaderCompileWorker.exe", "ShaderCompileWorker"}) {
        const int written = snprintf(out + bytes, sizeof(out) - bytes, "%s", name);
        bool exists = false;
        if (written > 0 && platform::PhysicalFileSystem().FileExists(out, strlen(out), exists) &&
            exists) {
            return true;
        }
    }

    return false;
}

// 워커를 띄울 수 없을 때(WorkerExecutable이 false) 시험을 건너뛴다고 알린다.
void SkipWithoutWorker(const char* name) noexcept {
    printf("[SKIP] %s: ShaderCompileWorker is not next to the test executable, or this platform "
           "has no child processes\n",
           name);
}

bool ReadConfig(const char* id, Array<uint8>& bytes) noexcept {
    char path[ChannelPathBytes];
    snprintf(path, sizeof(path), "%s/%s.json5", ShaderFormatDirectory, id);
    platform::File file;
    uint64 size = 0;
    if (!file.Open(path, platform::FileOpenMode::ReadExisting) || !file.Size(size) ||
        !bytes.TryResize(static_cast<usize>(size))) {
        return false;
    }

    const platform::FileTransfer read = file.ReadExact(bytes.Data(), bytes.Size());
    return static_cast<bool>(file.Close()) && static_cast<bool>(read.status);
}

// 요청 한 벌이다(형식 정의는 저장소 파일 byte).
struct RequestBuilder {
    RequestBuilder() noexcept : request(TestAllocator()), definitions(TestAllocator()) {
    }

    bool AddFormat(const char* id) noexcept {
        auto format = request.formats.TryEmplaceBack(TestAllocator());
        ShaderFormatDefinition definition;
        return format && format.Value()->id.TryAssign(id) &&
               ReadConfig(id, format.Value()->bytes) &&
               ParseShaderFormatDefinition(format.Value()->bytes.View(), id, definition) &&
               definitions.TryPushBack(definition);
    }

    bool AddJob(ShaderWorkerJobKind kind, const char* format, uint32 stage,
                const char* source) noexcept {
        auto job = request.jobs.TryEmplaceBack(TestAllocator());
        return job && (job.Value()->kind = kind, true) && job.Value()->formatId.TryAssign(format) &&
               (job.Value()->stage = stage, true) && job.Value()->entry.TryAssign("main") &&
               job.Value()->source.TryAssign(source);
    }

    bool Encode(Array<uint8>& bytes) noexcept {
        Array<const ShaderFormatDefinition*> pointers(TestAllocator());
        for (const ShaderFormatDefinition& definition : definitions) {
            if (!pointers.TryPushBack(&definition)) {
                return false;
            }
        }

        return MakeShaderWorkerHeader(pointers.View(), request.header) &&
               EncodeShaderWorkerRequest(request, bytes);
    }

    ShaderWorkerRequest request;
    Array<ShaderFormatDefinition> definitions;
};

// 워커 채널 한 벌(임시 작업 디렉터리)이다.
struct ChannelCase {
    ChannelCase() noexcept : channel(TestAllocator()), result(TestAllocator()) {
    }

    // 워커가 없으면 false(SKIP)다. ready에 준비 성공 여부를 둔다.
    bool Make(const char* tag, bool testHooks, bool& ready,
              const ShaderWorkerChannelHooks& hooks = {}) noexcept {
        ready = false;
        char worker[ChannelPathBytes];
        if (!WorkerExecutable(worker)) {
            return false;
        }

        char directory[FixturePathBytes];
        if (!fixture.Make(tag) || !fixture.Child("w", directory, sizeof(directory))) {
            return true;
        }

        ShaderWorkerLaunch launch;
        launch.executable = StringView(worker, strlen(worker));
        launch.workDirectory = StringView(directory, strlen(directory));
        launch.testHooks = testHooks;
        launch.hungJobMilliseconds = hungJobMilliseconds;
        ready = static_cast<bool>(channel.Start(launch, hooks));
        return true;
    }

    bool Run(RequestBuilder& builder) noexcept {
        Array<uint8> bytes(TestAllocator());
        if (!builder.Encode(bytes)) {
            return false;
        }

        channel.Run(bytes.View(), result);
        return true;
    }

    Fixture fixture;
    // Make 전에 바꾼다.
    uint32 hungJobMilliseconds = DefaultShaderHungJobMilliseconds;
    ShaderWorkerChannel channel;
    ShaderWorkerBatchResult result;
};

void PrintResult(const char* what, const ShaderWorkerBatchResult& result) noexcept {
    fprintf(stderr, "%s: outcome %s exit kind %u code %u diagnostics %.*s\n", what,
            ShaderWorkerBatchOutcomeName(result.outcome), static_cast<unsigned>(result.exit.kind),
            result.exit.code, static_cast<int>(result.diagnostics.ByteCount()),
            result.diagnostics.Data());
}

bool ExitedWith(const ShaderWorkerBatchResult& result, ShaderWorkerExit code) noexcept {
    const bool matched = result.outcome == ShaderWorkerBatchOutcome::WorkerExited &&
                         result.exit.kind == platform::ProcessExitKind::Exited &&
                         result.exit.code == static_cast<uint32>(code);
    if (!matched) {
        PrintResult(ShaderWorkerExitName(static_cast<int32>(code)), result);
    }

    return matched;
}

ShaderWorkerHeldAction TerminateHeld(void*, uint32, uint32, Span<const uint32>) noexcept {
    return ShaderWorkerHeldAction::Terminate;
}

// 부모 probe다: 워커를 --test-hooks로 띄워 SpawnChild(손자 = 이 실행 파일의 sleep probe)를 맡기고,
// 워커·손자 PID를 표준 출력에 쓴 뒤 표준 입력의 한 줄을 기다려 정리
// 없이(ExitProcessWithoutTeardown) 끝난다. argv: <exe> --process-probe shader-worker-parent
// <worker> <work-dir>
int ParentProbe(int argc, const char* const* argv) noexcept {
    constexpr int WorkerArgument = 3;
    constexpr int DirectoryArgument = 4;
    if (argc <= DirectoryArgument) {
        return ProbeUsageExit;
    }

    const char* worker = argv[WorkerArgument];
    const char* directory = argv[DirectoryArgument];
    char self[ChannelPathBytes];
    usize selfBytes = 0;
    RequestBuilder builder;
    if (!platform::GetExecutablePath(self, sizeof(self), selfBytes) ||
        !builder.AddJob(ShaderWorkerJobKind::SpawnChild, "", ShaderStageCompute, "")) {
        return ProbeUsageExit;
    }

    for (const char* argument :
         {static_cast<const char*>(self), "--process-probe", "sleep", "600000"}) {
        auto added = builder.request.jobs[0].hookArguments.TryEmplaceBack(TestAllocator());
        if (!added || !added.Value()->TryAssign(argument)) {
            return ProbeUsageExit;
        }
    }

    Array<uint8> bytes(TestAllocator());
    char input[ChannelPathBytes];
    snprintf(input, sizeof(input), "%s/input.1", directory);
    platform::File file;
    if (!platform::MakeDirectoryTree(platform::PhysicalFileSystem(), directory,
                                     strlen(directory)) ||
        !builder.Encode(bytes) || !file.Open(input, platform::FileOpenMode::CreateAlways) ||
        !file.WriteAll(bytes.Data(), bytes.Size()).status || !file.Close()) {
        return ProbeUsageExit;
    }

    char parent[16];
    snprintf(parent, sizeof(parent), "%u", platform::CurrentProcessId());
    const platform::ProcessArgument arguments[] = {
        {"--work-dir", 10},   {directory, strlen(directory)},
        {"--parent-pid", 12}, {parent, strlen(parent)},
        {"--worker", 8},      {"0", 1},
        {"--test-hooks", 12}};
    platform::ProcessStartInfo info;
    info.executable = worker;
    info.executableBytes = strlen(worker);
    info.arguments = arguments;
    info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
    info.input = platform::ProcessStreamMode::Pipe;
    info.output = platform::ProcessStreamMode::Pipe;
    info.error = platform::ProcessStreamMode::Null;
    platform::Process process;
    if (!process.Start(info) || !process.WriteInput("1\n", 2).status) {
        return ProbeUsageExit;
    }

    // `child <pid>`와 `held 1`을 기다린다.
    char lines[256] = {};
    usize received = 0;
    while (strstr(lines, "held 1") == nullptr) {
        const platform::FileTransfer read = process.Read(
            platform::ProcessStream::Output, lines + received, sizeof(lines) - 1 - received);
        if (!read.status || read.bytes == 0) {
            return ProbeUsageExit;
        }

        received += read.bytes;
    }

    const char* child = strstr(lines, "child ");
    if (child == nullptr) {
        return ProbeUsageExit;
    }

    char report[96];
    const int written = snprintf(report, sizeof(report), "worker %u\nchild %lu\n", process.Id(),
                                 strtoul(child + 6, nullptr, 10));
    if (written <= 0 || !test::WriteStandardStream(1, report, static_cast<usize>(written))) {
        return ProbeUsageExit;
    }

    char gate = 0;
    (void)test::ReadStandardInput(&gate, 1);
    // 정리 없이 끝난다(Process 소멸자가 워커를 끝내지 않게 — 부모 비정상 종료 모사).
    platform::ExitProcessWithoutTeardown(ParentDiedExit);
}

const bool ParentProbeRegistered =
    rocks::test::RegisterProcessProbe("shader-worker-parent", &ParentProbe);

// 자식 출력에서 "<name> <숫자>" 줄의 숫자를 읽는다.
uint32 ReportedId(const char* text, const char* name) noexcept {
    char key[16];
    snprintf(key, sizeof(key), "%s ", name);
    const char* found = strstr(text, key);
    return found == nullptr ? 0u : static_cast<uint32>(strtoul(found + strlen(key), nullptr, 10));
}

} // namespace

TEST(ShaderWorkerChannel_ReportsVersionMismatches) {
    ChannelCase test;
    bool ready = false;
    if (!test.Make("workerversion", false, ready)) {
        SkipWithoutWorker("ShaderWorkerChannel_ReportsVersionMismatches");
        return;
    }

    REQUIRE(ready);
    RequestBuilder base;
    REQUIRE(base.AddFormat("D3D12_SM6"));
    Array<uint8> good(TestAllocator());
    REQUIRE(base.Encode(good));

    // 메시지 버전·magic·잘림.
    {
        Array<uint8> bytes(TestAllocator());
        REQUIRE(bytes.TryAppend(good.View()));
        bytes[ShaderWorkerMagicBytes] ^= 0x7f;
        test.channel.Run(bytes.View(), test.result);
        CHECK(ExitedWith(test.result, ShaderWorkerExit::BadMessageVersion));
        CHECK(strstr(test.result.diagnostics.Data(), "rebuild ShaderCompileWorker") != nullptr);
        bytes[ShaderWorkerMagicBytes] ^= 0x7f;
        bytes[0] = 'X';
        test.channel.Run(bytes.View(), test.result);
        CHECK(ExitedWith(test.result, ShaderWorkerExit::BadInputFile));
        test.channel.Run(good.View().Left(ShaderWorkerPrefixBytes + 9), test.result);
        CHECK(ExitedWith(test.result, ShaderWorkerExit::BadInputFile));
    }

    // 툴체인 지문·결정적 수학 버전·도구 표.
    for (int field = 0; field < 3; ++field) {
        RequestBuilder builder;
        REQUIRE(builder.AddFormat("D3D12_SM6"));
        Array<uint8> bytes(TestAllocator());
        Array<const ShaderFormatDefinition*> pointers(TestAllocator());
        REQUIRE(pointers.TryPushBack(&builder.definitions[0]));
        REQUIRE(MakeShaderWorkerHeader(pointers.View(), builder.request.header));
        if (field == 0) {
            builder.request.header.toolchain.bytes[0] ^= 0xff;
        } else if (field == 1) {
            ++builder.request.header.mathVersion;
        } else {
            builder.request.header.toolTable.bytes[31] ^= 0xff;
        }

        REQUIRE(EncodeShaderWorkerRequest(builder.request, bytes));
        test.channel.Run(bytes.View(), test.result);
        if (field < 2) {
            CHECK(ExitedWith(test.result, ShaderWorkerExit::BadToolchain));
            CHECK(strstr(test.result.diagnostics.Data(), "rebuild ShaderCompileWorker") != nullptr);
        } else {
            CHECK(ExitedWith(test.result, ShaderWorkerExit::BadToolTable));
            CHECK(strstr(test.result.diagnostics.Data(), "tool table") != nullptr);
        }
    }

    // 처리기 버전: 형식 정의 processor.version을 하나 올린 요청은 워커의 D3D 처리기와 다르다(지금
    // 형식 정의의 버전을 읽어 쓰므로 처리기 버전을 올려도 이 시험은 고치지 않는다).
    {
        RequestBuilder builder;
        auto format = builder.request.formats.TryEmplaceBack(TestAllocator());
        REQUIRE(format && format.Value()->id.TryAssign("D3D12_SM6"));
        Array<uint8> original(TestAllocator());
        REQUIRE(ReadConfig("D3D12_SM6", original));
        ShaderFormatDefinition current;
        REQUIRE(ParseShaderFormatDefinition(original.View(), "D3D12_SM6", current));
        constexpr usize NeedleBytes = 48;
        char needle[NeedleBytes];
        char raised[NeedleBytes];
        const int needleLength = snprintf(needle, sizeof(needle),
                                          "\"module\": \"ShaderFormatD3D\", "
                                          "\"version\": %u",
                                          static_cast<unsigned>(current.moduleVersion));
        const int raisedLength = snprintf(raised, sizeof(raised),
                                          "\"module\": \"ShaderFormatD3D\", "
                                          "\"version\": %u",
                                          static_cast<unsigned>(current.moduleVersion + 1));
        REQUIRE(needleLength > 0 && raisedLength > 0);
        const StringView text(reinterpret_cast<const char*>(original.Data()), original.Size());
        usize at = IndexNone;
        for (usize index = 0; index + static_cast<usize>(needleLength) <= text.ByteCount();
             ++index) {
            if (memcmp(text.Data() + index, needle, static_cast<usize>(needleLength)) == 0) {
                at = index;
                break;
            }
        }

        REQUIRE(at != IndexNone);
        Array<uint8>& edited = format.Value()->bytes;
        REQUIRE(edited.TryAppend(original.View().Slice(0, at)));
        REQUIRE(edited.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(raised),
                                                   static_cast<usize>(raisedLength))));
        REQUIRE(edited.TryAppend(
            original.View().Slice(at + static_cast<usize>(needleLength),
                                  original.Size() - at - static_cast<usize>(needleLength))));
        ShaderFormatDefinition definition;
        REQUIRE(ParseShaderFormatDefinition(edited.View(), "D3D12_SM6", definition));
        REQUIRE(definition.moduleVersion == current.moduleVersion + 1);
        const ShaderFormatDefinition* pointers[] = {&definition};
        REQUIRE(MakeShaderWorkerHeader(pointers, builder.request.header));
        Array<uint8> bytes(TestAllocator());
        REQUIRE(EncodeShaderWorkerRequest(builder.request, bytes));
        test.channel.Run(bytes.View(), test.result);
        CHECK(ExitedWith(test.result, ShaderWorkerExit::BadFormatVersion));
        CHECK(strstr(test.result.diagnostics.Data(), "rebuild ShaderCompileWorker") != nullptr);
    }

    // 끝난 워커 뒤의 묶음은 새 워커가 처리한다.
    test.channel.Run(good.View(), test.result);
    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    test.channel.Shutdown();
    test.channel.Run(good.View(), test.result);
    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::ShutDown);
}

TEST(ShaderWorkerChannel_QueriesToolsAndCompiles) {
    ChannelCase test;
    bool ready = false;
    if (!test.Make("workercompile", false, ready)) {
        SkipWithoutWorker("ShaderWorkerChannel_QueriesToolsAndCompiles");
        return;
    }

    REQUIRE(ready);
    RequestBuilder query;
    query.request.kind = ShaderWorkerRequestKind::ToolQuery;
    REQUIRE(test.Run(query));
    REQUIRE(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    bool bootstrapped = !test.result.response.tools.IsEmpty();
    bool listsDxc = false;
    for (const ShaderWorkerToolCheck& tool : test.result.response.tools) {
        listsDxc = listsDxc || tool.name.View() == StringView(DxcToolName);
        bootstrapped = bootstrapped && tool.state == ShaderWorkerToolState::Ready;
    }

    CHECK(listsDxc);
    // system 도구(MetalToolchain)는 지문 칸으로 따로 온다.
    bool listsMetal = false;
    for (const ShaderWorkerSystemTool& tool : test.result.response.systemTools) {
        listsMetal = listsMetal || tool.name.View() == StringView(MetalToolName);
    }

    CHECK(listsMetal);

    // hook job은 --test-hooks 없는 워커에서 ToolError다(워커는 계속 돈다).
    RequestBuilder hook;
    REQUIRE(hook.AddJob(ShaderWorkerJobKind::Crash, "", ShaderStageCompute, ""));
    REQUIRE(test.Run(hook));
    REQUIRE(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    REQUIRE(test.result.response.jobs.Size() == 1);
    CHECK(test.result.response.jobs[0].status == ShaderWorkerJobStatus::ToolError);
    // hook job은 진행 줄을 쓰지 않는다(SC4 — Compile job만).
    CHECK(test.result.reportedJobs == 0);

    if (!bootstrapped) {
        printf("[SKIP] ShaderWorkerChannel_QueriesToolsAndCompiles: shader tool store is not "
               "bootstrapped (dotnet msbuild Rocks.proj /t:ThirdPartyBootstrap)\n");
        return;
    }

    RequestBuilder compile;
    REQUIRE(compile.AddFormat("D3D12_SM6") && compile.AddFormat("VULKAN_SM5") &&
            compile.AddFormat("D3D11_SM5"));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "D3D12_SM6", ShaderStageCompute,
                           ComputeSource));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "VULKAN_SM5", ShaderStageCompute,
                           ComputeSource));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "D3D12_SM6", ShaderStageCompute,
                           BrokenSource));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "D3D11_SM5", ShaderStageCompute,
                           ComputeSource));
    REQUIRE(test.Run(compile));
    REQUIRE(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    REQUIRE(test.result.response.jobs.Size() == 4);
    // 실패한 job도 끝난 job이라 진행 줄이 job마다 하나다(SC4).
    CHECK(test.result.reportedJobs == 4);
    const ShaderWorkerJobResult& dxil = test.result.response.jobs[0];
    const ShaderWorkerJobResult& spirv = test.result.response.jobs[1];
    if (dxil.status != ShaderWorkerJobStatus::Success ||
        spirv.status != ShaderWorkerJobStatus::Success) {
        fprintf(stderr, "DXIL: %.*s\nSPIR-V: %.*s\n",
                static_cast<int>(dxil.diagnostics.ByteCount()), dxil.diagnostics.Data(),
                static_cast<int>(spirv.diagnostics.ByteCount()), spirv.diagnostics.Data());
    }

    REQUIRE(dxil.status == ShaderWorkerJobStatus::Success && dxil.values.Size() == 2 &&
            dxil.values[1].id == 1);
    CHECK(dxil.values[0].id == 0 && dxil.values[0].bytes.Size() > 20 &&
          memcmp(dxil.values[0].bytes.Data(), "DXBC", 4) == 0 && dxil.diagnostics.IsEmpty());
    REQUIRE(spirv.status == ShaderWorkerJobStatus::Success && spirv.values.Size() == 2 &&
            spirv.values[1].id == 1);
    CHECK(spirv.values[0].bytes.Size() % 4 == 0 && spirv.values[0].bytes[0] == 0x03 &&
          spirv.values[0].bytes[1] == 0x02 && spirv.values[0].bytes[2] == 0x23 &&
          spirv.values[0].bytes[3] == 0x07);
    // 컴파일 오류는 진단과 함께 CompileError, FXC 경로(D3D11_SM5)는 DXBC다(SH1e).
    CHECK(test.result.response.jobs[2].status == ShaderWorkerJobStatus::CompileError &&
          test.result.response.jobs[2].values.IsEmpty() &&
          strstr(test.result.response.jobs[2].diagnostics.Data(), "undefined_name_c") != nullptr);
    CHECK(test.result.response.jobs[3].status == ShaderWorkerJobStatus::Success &&
          test.result.response.jobs[3].values.Size() == 2 &&
          memcmp(test.result.response.jobs[3].values[0].bytes.Data(), "DXBC", 4) == 0);

    // 같은 입력은 같은 byte다(워커를 새로 띄워도).
    Array<uint8> first(TestAllocator());
    REQUIRE(first.TryAppend(dxil.values[0].bytes.View()));
    test.channel.Shutdown();
    ChannelCase again;
    REQUIRE(again.Make("workercompile2", false, ready) && ready);
    REQUIRE(again.Run(compile));
    REQUIRE(again.result.outcome == ShaderWorkerBatchOutcome::Completed);
    const Array<uint8>& second = again.result.response.jobs[0].values[0].bytes;
    CHECK(second.Size() == first.Size() && memcmp(second.Data(), first.Data(), first.Size()) == 0);
}

// 지금 묶음 결과의 job 하나다(진단을 찍고 상태를 대조한다).
bool JobIs(const ShaderWorkerBatchResult& result, usize index, ShaderWorkerJobStatus status,
           const char* what) noexcept {
    if (index >= result.response.jobs.Size()) {
        fprintf(stderr, "%s: job %zu is missing\n", what, index);
        return false;
    }

    const ShaderWorkerJobResult& job = result.response.jobs[index];
    if (job.status != status) {
        fprintf(stderr, "%s: status %u, diagnostics %.*s\n", what,
                static_cast<unsigned>(job.status), static_cast<int>(job.diagnostics.ByteCount()),
                job.diagnostics.Data());
        return false;
    }

    return true;
}

StringView CodeText(const ShaderWorkerJobResult& job) noexcept {
    return job.values.IsEmpty()
               ? StringView()
               : StringView(reinterpret_cast<const char*>(job.values[0].bytes.Data()),
                            job.values[0].bytes.Size());
}

TEST(ShaderWorkerChannel_CompilesRemainingFormats) {
    ChannelCase test;
    bool ready = false;
    if (!test.Make("workerformats", false, ready)) {
        SkipWithoutWorker("ShaderWorkerChannel_CompilesRemainingFormats");
        return;
    }

    REQUIRE(ready);
    RequestBuilder query;
    query.request.kind = ShaderWorkerRequestKind::ToolQuery;
    REQUIRE(test.Run(query));
    REQUIRE(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    bool bootstrapped = !test.result.response.tools.IsEmpty();
    for (const ShaderWorkerToolCheck& tool : test.result.response.tools) {
        bootstrapped = bootstrapped && tool.state == ShaderWorkerToolState::Ready;
    }

    // Metal 도구 지문(SH1e E7): 찾았으면 버전과 두 실행 파일 SHA가 있다.
    bool metalFound = false;
    for (const ShaderWorkerSystemTool& tool : test.result.response.systemTools) {
        if (tool.name.View() == StringView(MetalToolName)) {
            metalFound = tool.found;
            CHECK(!tool.found ||
                  (!tool.version.IsEmpty() && !(tool.executables[0] == ContentHash{}) &&
                   !(tool.executables[1] == ContentHash{})));
        }
    }

    if (!bootstrapped) {
        printf("[SKIP] ShaderWorkerChannel_CompilesRemainingFormats: shader tool store is not "
               "bootstrapped (dotnet msbuild Rocks.proj /t:ThirdPartyBootstrap)\n");
        return;
    }

    // FXC가 받지 않는 원문(namespace)은 대체 경로(DXC → SPIR-V → HLSL 5.0 → FXC)로 DXBC가 된다.
    constexpr char NamespaceSource[] =
        "namespace Util { uint Twice(uint v) { return v * 2; } }\n"
        "RWStructuredBuffer<uint> Output;\n"
        "[numthreads(4, 1, 1)]\n"
        "void main(uint3 id : SV_DispatchThreadID) { Output[id.x] = Util::Twice(id.x); }\n";
    constexpr char VertexSource[] = "float4 main(uint id : SV_VertexID) : SV_Position {\n"
                                    "    return float4(float(id), 0.0, 0.5, 1.0);\n"
                                    "}\n";
    // ESSL 320은 r11g11b10f storage image를 받지 않는다(형식 unsupportedImageFormats).
    constexpr char PackedImageSource[] =
        "[[vk::image_format(\"r11g11b10f\")]] RWTexture2D<float3> Image;\n"
        "[numthreads(1, 1, 1)]\n"
        "void main(uint3 id : SV_DispatchThreadID) { Image[id.xy] = float3(1.0, 0.0, 0.0); }\n";
    RequestBuilder compile;
    REQUIRE(compile.AddFormat("D3D11_SM5") && compile.AddFormat("GLES31_ANDROID") &&
            compile.AddFormat("GLES31_PC") && compile.AddFormat("METAL_SM5"));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "D3D11_SM5", ShaderStageCompute,
                           ComputeSource));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "D3D11_SM5", ShaderStageCompute,
                           ComputeSource));
    compile.request.jobs[1].options.hlsl2021 = true;
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "D3D11_SM5", ShaderStageCompute,
                           NamespaceSource));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "D3D11_SM5", ShaderStageCompute,
                           BrokenSource));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "GLES31_ANDROID", ShaderStageCompute,
                           ComputeSource));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "GLES31_ANDROID", ShaderStageVertex,
                           VertexSource));
    REQUIRE(
        compile.AddJob(ShaderWorkerJobKind::Compile, "GLES31_PC", ShaderStageVertex, VertexSource));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "GLES31_PC", ShaderStageCompute,
                           PackedImageSource));
    REQUIRE(compile.AddJob(ShaderWorkerJobKind::Compile, "METAL_SM5", ShaderStageCompute,
                           ComputeSource));
    REQUIRE(test.Run(compile));
    REQUIRE(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    REQUIRE(test.result.response.jobs.Size() == 9);
    CHECK(test.result.reportedJobs == 9);
    const auto& jobs = test.result.response.jobs;

    // D3D11: FXC 직접, HLSL 2021(대체 경로), FXC 오류 뒤 대체 경로 성공, 두 경로 모두 실패.
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(JobIs(test.result, index, ShaderWorkerJobStatus::Success, "D3D11_SM5"));
        CHECK(jobs[index].values.Size() == 2 && jobs[index].values[0].bytes.Size() > 20 &&
              memcmp(jobs[index].values[0].bytes.Data(), "DXBC", 4) == 0);
    }

    CHECK(JobIs(test.result, 3, ShaderWorkerJobStatus::CompileError, "D3D11_SM5 broken"));
    CHECK(strstr(jobs[3].diagnostics.Data(), "FXC: ") != nullptr &&
          strstr(jobs[3].diagnostics.Data(), "fallback") != nullptr &&
          strstr(jobs[3].diagnostics.Data(), "undefined_name_c") != nullptr);

    // ESSL: #version 320 es, Android만 clip space 보정(fixup_clipspace·flip_vert_y).
    for (usize index = 4; index < 7; ++index) {
        REQUIRE(JobIs(test.result, index, ShaderWorkerJobStatus::Success, "GLES"));
        CHECK(CodeText(jobs[index]).StartsWith("#version 320 es", StringComparison::CaseSensitive));
    }

    CHECK(CodeText(jobs[5]).Contains("gl_Position.y = -gl_Position.y",
                                     StringComparison::CaseSensitive));
    CHECK(!CodeText(jobs[6]).Contains("gl_Position.y = -gl_Position.y",
                                      StringComparison::CaseSensitive));
    CHECK(JobIs(test.result, 7, ShaderWorkerJobStatus::CompileError, "GLES r11g11b10f") &&
          strstr(jobs[7].diagnostics.Data(), "r11g11b10f") != nullptr);

    // Metal: 도구가 없으면 MSL만 내고 성공하지 않는다(UnsupportedCapability).
    if (metalFound) {
        CHECK(JobIs(test.result, 8, ShaderWorkerJobStatus::Success, "METAL_SM5"));
    } else {
        CHECK(JobIs(test.result, 8, ShaderWorkerJobStatus::UnsupportedCapability, "METAL_SM5") &&
              jobs[8].values.IsEmpty());
    }

    // 같은 입력은 같은 byte다(워커를 새로 띄워도 — ESSL·DXBC).
    Array<uint8> dxbc(TestAllocator());
    Array<uint8> essl(TestAllocator());
    REQUIRE(dxbc.TryAppend(jobs[2].values[0].bytes.View()) &&
            essl.TryAppend(jobs[5].values[0].bytes.View()));
    test.channel.Shutdown();
    ChannelCase again;
    REQUIRE(again.Make("workerformats2", false, ready) && ready);
    REQUIRE(again.Run(compile));
    REQUIRE(again.result.outcome == ShaderWorkerBatchOutcome::Completed);
    const auto& repeated = again.result.response.jobs;
    REQUIRE(repeated.Size() == 9 && !repeated[2].values.IsEmpty() && !repeated[5].values.IsEmpty());
    CHECK(repeated[2].values[0].bytes.Size() == dxbc.Size() &&
          memcmp(repeated[2].values[0].bytes.Data(), dxbc.Data(), dxbc.Size()) == 0);
    CHECK(repeated[5].values[0].bytes.Size() == essl.Size() &&
          memcmp(repeated[5].values[0].bytes.Data(), essl.Data(), essl.Size()) == 0);
}

TEST(ShaderWorkerChannel_TerminatesHeldWorker) {
    ShaderWorkerChannelHooks hooks;
    hooks.held = &TerminateHeld;
    ChannelCase test;
    bool ready = false;
    if (!test.Make("workerheld", true, ready, hooks)) {
        SkipWithoutWorker("ShaderWorkerChannel_TerminatesHeldWorker");
        return;
    }

    REQUIRE(ready);
    RequestBuilder hold;
    REQUIRE(hold.AddJob(ShaderWorkerJobKind::Hold, "", ShaderStageCompute, ""));
    REQUIRE(test.Run(hold));
    // hook이 끝내기를 골랐다: 채널 스레드가 워커를 끝내고 그 종료를 보고한다.
    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::WorkerExited);
    CHECK(test.result.exit.kind == platform::ProcessExitKind::Terminated);
    const uint32 terminated = test.result.workerProcessId;

    // 같은 채널의 다음 묶음은 새 워커가 처리한다(빈 컴파일 묶음).
    RequestBuilder empty;
    REQUIRE(test.Run(empty));
    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    CHECK(test.result.workerProcessId != 0 && test.result.workerProcessId != terminated);
}

// held hook: 묶음 token을 취소하고 워커를 막힌 채 둔다(취소 gate — 다음 읽기에서 채널이 취소를
// 본다).
ShaderWorkerHeldAction CancelHeld(void* context, uint32, uint32, Span<const uint32>) noexcept {
    static_cast<CancelSource*>(context)->Cancel();
    return ShaderWorkerHeldAction::Keep;
}

// SC4 묶음 취소: 취소된 token의 대기 묶음은 워커를 띄우지 않고 Cancelled다. 진행 중 묶음(SpawnChild
// — 손자 probe를 띄우고 held)은 hook이 token을 취소하면 채널이 워커와 손자를 끝내고 Cancelled로
// 보고한다(남은 프로세스 없음). 다음 묶음은 새 워커가 처리한다.
TEST(ShaderWorkerChannel_CancelsQueuedAndRunningBatches) {
    auto source = CancelSource::Create(TestAllocator());
    REQUIRE(source);
    ShaderWorkerChannelHooks hooks;
    hooks.held = &CancelHeld;
    hooks.context = &source.Value();
    ChannelCase test;
    bool ready = false;
    if (!test.Make("workercancel", true, ready, hooks) || !test::ProcessSpawnExpected()) {
        SkipWithoutWorker("ShaderWorkerChannel_CancelsQueuedAndRunningBatches");
        return;
    }

    REQUIRE(ready);
    // 대기 묶음: 이미 취소된 token이다.
    auto early = CancelSource::Create(TestAllocator());
    REQUIRE(early);
    early.Value().Cancel();
    RequestBuilder empty;
    Array<uint8> emptyBytes(TestAllocator());
    REQUIRE(empty.Encode(emptyBytes));
    {
        ShaderWorkerTicket ticket;
        ticket.request = emptyBytes.View();
        ticket.out = &test.result;
        ticket.cancel = early.Value().Token();
        test.channel.Post(ticket);
        ShaderWorkerChannel::Wait(ticket);
    }

    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::Cancelled);
    CHECK(test.channel.WorkersStarted() == 0);

    // 진행 중 묶음: 손자 probe를 띄우고 held를 쓴 워커다.
    char self[ChannelPathBytes];
    usize selfBytes = 0;
    REQUIRE(platform::GetExecutablePath(self, sizeof(self), selfBytes));
    RequestBuilder spawn;
    REQUIRE(spawn.AddJob(ShaderWorkerJobKind::SpawnChild, "", ShaderStageCompute, ""));
    for (const char* argument :
         {static_cast<const char*>(self), "--process-probe", "sleep", "600000"}) {
        auto added = spawn.request.jobs[0].hookArguments.TryEmplaceBack(TestAllocator());
        REQUIRE(added && added.Value()->TryAssign(argument));
    }

    Array<uint8> spawnBytes(TestAllocator());
    REQUIRE(spawn.Encode(spawnBytes));
    {
        ShaderWorkerTicket ticket;
        ticket.request = spawnBytes.View();
        ticket.out = &test.result;
        ticket.cancel = source.Value().Token();
        test.channel.Post(ticket);
        ShaderWorkerChannel::Wait(ticket);
    }

    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::Cancelled);
    CHECK(!test.result.diagnostics.IsEmpty());
    REQUIRE(test.result.children.Size() == 1);
    const uint32 worker = test.result.workerProcessId;
    const uint32 child = test.result.children[0];
    REQUIRE(worker != 0 && child != 0);
    CHECK(platform::WaitForProcessExit(worker, ExitWaitMilliseconds) ==
          platform::WaitResult::Signaled);
    CHECK(platform::WaitForProcessExit(child, ExitWaitMilliseconds) ==
          platform::WaitResult::Signaled);

    // 취소될 수 없는 token의 다음 묶음은 새 워커가 처리한다.
    REQUIRE(test.Run(empty));
    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    CHECK(test.result.workerProcessId != 0 && test.result.workerProcessId != worker);
    CHECK(test.channel.WorkersStarted() == 2);
}

TEST(ShaderWorkerChannel_ReportsCrashAndAssert) {
    ChannelCase test;
    bool ready = false;
    if (!test.Make("workercrash", true, ready)) {
        SkipWithoutWorker("ShaderWorkerChannel_ReportsCrashAndAssert");
        return;
    }

    REQUIRE(ready);
    for (const ShaderWorkerJobKind kind :
         {ShaderWorkerJobKind::Crash, ShaderWorkerJobKind::Assert}) {
        RequestBuilder failing;
        REQUIRE(failing.AddJob(kind, "", ShaderStageCompute, ""));
        REQUIRE(test.Run(failing));
        // 대화상자 없이 끝나야 여기에 온다(채널은 워커 종료까지 기다린다).
        CHECK(test.result.outcome == ShaderWorkerBatchOutcome::WorkerExited);
        CHECK(test.result.exit.code != 0);
        CHECK(!test.result.diagnostics.IsEmpty());
        // 다른 묶음은 성공한다.
        RequestBuilder query;
        query.request.kind = ShaderWorkerRequestKind::ToolQuery;
        REQUIRE(test.Run(query));
        CHECK(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    }
}

// 죽은 워커의 묶음을 다시 하는 시험(16.8절 SSD114)의 job이다. 형식 정의를 넣지 않으므로 도구
// 저장소가 없어도 모든 job이 ToolError로 끝난다. marker는 worker_test_marker의 이름이고 nullptr이면
// 평범한 job이다.
bool AddMarkedJob(RequestBuilder& builder, const char* marker) noexcept {
    return builder.AddJob(ShaderWorkerJobKind::Compile, "TestFormat", ShaderStageCompute,
                          marker != nullptr ? marker : "void main() {}\n");
}

// 진행 줄의 순계수다. 버린 줄을 뺀다.
struct ProgressCount {
    static void Job(void* context, uint32) noexcept {
        ++static_cast<ProgressCount*>(context)->reported;
    }

    static void Dropped(void* context, uint32 count) noexcept {
        auto& self = *static_cast<ProgressCount*>(context);
        self.reported -= count;
        self.dropped += count;
        if (self.cancel != nullptr) {
            self.cancel->Cancel();
        }
    }

    ShaderWorkerProgress Sink() noexcept {
        ShaderWorkerProgress progress;
        progress.job = &Job;
        progress.dropped = &Dropped;
        progress.context = this;
        return progress;
    }

    uint32 reported = 0;
    uint32 dropped = 0;
    CancelSource* cancel = nullptr;
};

bool RunCounted(ChannelCase& test, RequestBuilder& builder, ProgressCount& count,
                const CancelToken& cancel = {}) noexcept {
    Array<uint8> bytes(TestAllocator());
    if (!builder.Encode(bytes)) {
        return false;
    }

    ShaderWorkerTicket ticket;
    ticket.request = bytes.View();
    ticket.out = &test.result;
    ticket.progress = count.Sink();
    ticket.cancel = cancel;
    test.channel.Post(ticket);
    ShaderWorkerChannel::Wait(ticket);
    return true;
}

// 실패 목록이 expected(오름차순이 아니어도 된다)와 같은가다.
bool FailedJobsAre(const ShaderWorkerBatchResult& result,
                   std::initializer_list<uint32> expected) noexcept {
    if (result.failures.Size() != expected.size()) {
        return false;
    }

    for (const uint32 job : expected) {
        bool found = false;
        for (const ShaderWorkerJobFailure& failure : result.failures) {
            found = found || failure.job == job;
        }

        if (!found) {
            return false;
        }
    }

    return true;
}

bool AsksForRebuild(const String& diagnostics) noexcept {
    return diagnostics.View().Contains("rebuild", StringComparison::CaseSensitive);
}

// 한 job이 워커를 죽이면 그 job만 실패한다. 종료 코드 3으로 죽어도 버전 불일치로 알리지 않는다.
TEST(ShaderWorkerChannel_FindsTheJobThatKillsTheWorker) {
    ChannelCase test;
    bool ready = false;
    if (!test.Make("workersuspect", true, ready)) {
        SkipWithoutWorker("ShaderWorkerChannel_FindsTheJobThatKillsTheWorker");
        return;
    }

    REQUIRE(ready);
    constexpr uint32 JobCount = 5;
    constexpr uint32 Culprit = 2;
    uint32 started = 0;
    for (const char* marker : {worker_test_marker::Crash, worker_test_marker::Abort}) {
        RequestBuilder batch;
        for (uint32 job = 0; job < JobCount; ++job) {
            REQUIRE(AddMarkedJob(batch, job == Culprit ? marker : nullptr));
        }

        ProgressCount count;
        REQUIRE(RunCounted(test, batch, count));
        if (test.result.outcome != ShaderWorkerBatchOutcome::Completed) {
            PrintResult(marker, test.result);
        }

        REQUIRE(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
        REQUIRE(test.result.response.jobs.Size() == JobCount);
        REQUIRE(FailedJobsAre(test.result, {Culprit}));
        const ShaderWorkerJobFailure& failure = test.result.failures[0];
        CHECK(failure.exit.code != 0 && !failure.diagnostics.IsEmpty() &&
              !AsksForRebuild(failure.diagnostics));
        CHECK(test.result.recovered.IsEmpty());
        // 나머지 job은 자기 결과를 받는다(이 형식은 없다는 진단).
        for (uint32 job = 0; job < JobCount; ++job) {
            const ShaderWorkerJobResult& result = test.result.response.jobs[job];
            CHECK(result.status == ShaderWorkerJobStatus::ToolError);
            CHECK(result.diagnostics.View().Contains(
                      "TestFormat", StringComparison::CaseSensitive) == (job != Culprit));
        }

        // 첫 실행의 두 줄을 버리고 나머지 넷만 센다.
        CHECK(count.reported == JobCount - 1 && count.dropped == Culprit &&
              test.result.reportedJobs == count.reported);
        // 묶음, 혼자, 나머지의 워커 셋이다. 나머지를 한 워커는 다음 묶음이 이어 쓴다.
        started += started == 0 ? 3u : 2u;
        CHECK(test.channel.WorkersStarted() == started);
    }
}

// 여러 job이 죽여도 그 job들만 실패한다(횟수 상한이 없다). 첫 job과 마지막 job도 든다.
TEST(ShaderWorkerChannel_FindsEveryJobThatKillsTheWorker) {
    ChannelCase test;
    bool ready = false;
    if (!test.Make("workersuspects", true, ready)) {
        SkipWithoutWorker("ShaderWorkerChannel_FindsEveryJobThatKillsTheWorker");
        return;
    }

    REQUIRE(ready);
    constexpr uint32 JobCount = 12;
    RequestBuilder batch;
    for (uint32 job = 0; job < JobCount; ++job) {
        const bool culprit = job == 0 || job == 3 || job == 4 || job == JobCount - 1;
        REQUIRE(AddMarkedJob(batch, culprit ? worker_test_marker::Crash : nullptr));
    }

    ProgressCount count;
    REQUIRE(RunCounted(test, batch, count));
    REQUIRE(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    CHECK(FailedJobsAre(test.result, {0, 3, 4, JobCount - 1}));
    CHECK(count.reported == JobCount - 4 && test.result.reportedJobs == count.reported);

    // 모든 job이 죽이면 성공한 결과 없이 모두 실패다.
    RequestBuilder all;
    REQUIRE(AddMarkedJob(all, worker_test_marker::Crash));
    REQUIRE(AddMarkedJob(all, worker_test_marker::Crash));
    ProgressCount none;
    REQUIRE(RunCounted(test, all, none));
    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    CHECK(FailedJobsAre(test.result, {0, 1}));
    CHECK(none.reported == 0 && test.result.reportedJobs == 0);
}

// 묶음에서만 죽는 job은 혼자 다시 해서 결과를 받는다.
TEST(ShaderWorkerChannel_RecoversTheJobThatOnlyDiesInABatch) {
    ChannelCase test;
    bool ready = false;
    if (!test.Make("workerrecover", true, ready)) {
        SkipWithoutWorker("ShaderWorkerChannel_RecoversTheJobThatOnlyDiesInABatch");
        return;
    }

    REQUIRE(ready);
    RequestBuilder batch;
    REQUIRE(AddMarkedJob(batch, nullptr));
    REQUIRE(AddMarkedJob(batch, worker_test_marker::CrashInBatch));
    REQUIRE(AddMarkedJob(batch, nullptr));
    ProgressCount count;
    REQUIRE(RunCounted(test, batch, count));
    REQUIRE(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
    CHECK(test.result.failures.IsEmpty());
    REQUIRE(test.result.recovered.Size() == 1);
    CHECK(test.result.recovered[0] == 1);
    CHECK(count.reported == 3 && test.result.reportedJobs == 3);
    for (const ShaderWorkerJobResult& result : test.result.response.jobs) {
        CHECK(result.diagnostics.View().Contains("TestFormat", StringComparison::CaseSensitive));
    }

    // 혼자 한 워커가 나머지도 한다.
    CHECK(test.channel.WorkersStarted() == 2);
}

// 하던 job 없이 죽으면 아무도 의심하지 않고 묶음 전체를 한 번만 다시 한다.
TEST(ShaderWorkerChannel_RepeatsTheBatchOnceWithoutASuspect) {
    struct Expected {
        const char* marker;
        ShaderWorkerBatchOutcome outcome;
        // 표지가 든 묶음까지 띄운 워커 수다.
        uint32 workers;
        // 그 묶음 뒤에 보낸 평범한 묶음까지 띄운 워커 수다.
        uint32 workersAfter;
    };

    const Expected expectations[] = {
        {worker_test_marker::CrashAfterJobsOnce, ShaderWorkerBatchOutcome::Completed, 2, 2},
        // 묶음은 이미 끝났다. 다음 묶음이 죽은 워커를 만난다.
        {worker_test_marker::CrashAfterBatchOnce, ShaderWorkerBatchOutcome::Completed, 1, 2},
        {worker_test_marker::CrashBeforeJobs, ShaderWorkerBatchOutcome::WorkerExited, 2, 3}};
    for (const Expected& expected : expectations) {
        ChannelCase test;
        bool ready = false;
        if (!test.Make("workerwhole", true, ready)) {
            SkipWithoutWorker("ShaderWorkerChannel_RepeatsTheBatchOnceWithoutASuspect");
            return;
        }

        REQUIRE(ready);
        RequestBuilder batch;
        REQUIRE(AddMarkedJob(batch, nullptr));
        REQUIRE(AddMarkedJob(batch, expected.marker));
        ProgressCount count;
        REQUIRE(RunCounted(test, batch, count));
        if (test.result.outcome != expected.outcome) {
            PrintResult(expected.marker, test.result);
        }

        CHECK(test.result.outcome == expected.outcome);
        CHECK(test.result.failures.IsEmpty() && test.result.recovered.IsEmpty());
        const bool completed = expected.outcome == ShaderWorkerBatchOutcome::Completed;
        CHECK(count.reported == (completed ? 2u : 0u) &&
              test.result.reportedJobs == count.reported);
        CHECK(completed || !AsksForRebuild(test.result.diagnostics));
        CHECK(test.channel.WorkersStarted() == expected.workers);

        RequestBuilder plain;
        REQUIRE(AddMarkedJob(plain, nullptr));
        ProgressCount after;
        REQUIRE(RunCounted(test, plain, after));
        CHECK(test.result.outcome == ShaderWorkerBatchOutcome::Completed &&
              test.result.failures.IsEmpty() && after.reported == 1);
        CHECK(test.channel.WorkersStarted() == expected.workersAfter);
    }
}

// 다시 하는 동안의 취소도 묶음을 Cancelled로 끝낸다. 첫 실행의 줄을 버릴 때 취소하므로 다시 하는
// 실행은 워커를 띄우지 않는다.
TEST(ShaderWorkerChannel_CancelsTheRepeatedBatch) {
    ChannelCase test;
    bool ready = false;
    if (!test.Make("workerrepeatcancel", true, ready)) {
        SkipWithoutWorker("ShaderWorkerChannel_CancelsTheRepeatedBatch");
        return;
    }

    REQUIRE(ready);
    auto source = CancelSource::Create(TestAllocator());
    REQUIRE(source);
    RequestBuilder batch;
    REQUIRE(AddMarkedJob(batch, nullptr));
    REQUIRE(AddMarkedJob(batch, worker_test_marker::Crash));
    ProgressCount count;
    count.cancel = &source.Value();
    REQUIRE(RunCounted(test, batch, count, source.Value().Token()));
    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::Cancelled);
    CHECK(count.reported == 0 && test.result.reportedJobs == 0);
    CHECK(test.channel.WorkersStarted() == 1);
}

// 멈춘 워커 시험(16.8절 SSD115)의 시계다. 워커가 멈췄다고 알린(held) 뒤에만 시간이 가고, 한도에
// 닿으면 다시 멈춘다. 그래서 다시 하는 묶음은 멈춘 것으로 보이지 않는다. 채널 스레드만 쓴다.
struct HangClock {
    static constexpr uint64 NanosecondsPerMillisecond = 1'000'000;
    static constexpr uint64 Steps = 6;

    static ShaderWorkerHeldAction Held(void* context, uint32, uint32, Span<const uint32>) noexcept {
        auto& self = *static_cast<HangClock*>(context);
        ++self.held;
        self.left = Steps;
        return ShaderWorkerHeldAction::Keep;
    }

    static ShaderWorkerWatchSample Sample(void* context) noexcept {
        auto& self = *static_cast<HangClock*>(context);
        if (self.left > 0) {
            --self.left;
            const uint64 step = ShaderWorkerWatch::MaxStepMilliseconds * NanosecondsPerMillisecond;
            self.sample.now += step;
            self.sample.cpu += self.isSpinning ? step : 0;
        }

        return self.sample;
    }

    ShaderWorkerWatchSample sample;
    uint64 left = 0;
    uint32 held = 0;
    bool isSpinning = false;
};

// 멈춘 job만 실패하고 다시 하지 않는다. 나머지는 새 워커가 한다. 도는 멈춤과 자는 멈춤이 같다.
TEST(ShaderWorkerChannel_StopsTheHungWorkerAndFinishesTheRest) {
    for (const bool isSpinning : {false, true}) {
        HangClock clock;
        clock.isSpinning = isSpinning;
        ShaderWorkerChannelHooks hooks;
        hooks.held = &HangClock::Held;
        hooks.sample = &HangClock::Sample;
        hooks.context = &clock;
        ChannelCase test;
        test.hungJobMilliseconds =
            static_cast<uint32>(HangClock::Steps) * ShaderWorkerWatch::MaxStepMilliseconds;
        bool ready = false;
        if (!test.Make("workerhang", true, ready, hooks)) {
            SkipWithoutWorker("ShaderWorkerChannel_StopsTheHungWorkerAndFinishesTheRest");
            return;
        }

        REQUIRE(ready);
        constexpr uint32 JobCount = 4;
        constexpr uint32 Hung = 1;
        RequestBuilder batch;
        for (uint32 job = 0; job < JobCount; ++job) {
            REQUIRE(AddMarkedJob(batch, job == Hung ? worker_test_marker::Hang : nullptr));
        }

        ProgressCount count;
        REQUIRE(RunCounted(test, batch, count));
        if (test.result.outcome != ShaderWorkerBatchOutcome::Completed) {
            PrintResult("hang", test.result);
        }

        REQUIRE(test.result.outcome == ShaderWorkerBatchOutcome::Completed);
        REQUIRE(FailedJobsAre(test.result, {Hung}));
        CHECK(test.result.failures[0].diagnostics.View().Contains("timed out",
                                                                  StringComparison::CaseSensitive));
        CHECK(test.result.recovered.IsEmpty());
        for (uint32 job = 0; job < JobCount; ++job) {
            CHECK(test.result.response.jobs[job].diagnostics.View().Contains(
                      "TestFormat", StringComparison::CaseSensitive) == (job != Hung));
        }

        // 멈춘 job은 한 번만 했다.
        CHECK(clock.held == 1 && test.channel.WorkersStarted() == 2);
        CHECK(count.reported == JobCount - 1 && test.result.reportedJobs == count.reported);
    }
}

// 다시 할 수 없는 요청이 멈추면 묶음 전체가 실패한다. 다음 묶음은 새 워커가 한다.
TEST(ShaderWorkerChannel_FailsTheHungBatchThatCannotBeRepeated) {
    HangClock clock;
    ShaderWorkerChannelHooks hooks;
    hooks.held = &HangClock::Held;
    hooks.sample = &HangClock::Sample;
    hooks.context = &clock;
    ChannelCase test;
    test.hungJobMilliseconds =
        static_cast<uint32>(HangClock::Steps) * ShaderWorkerWatch::MaxStepMilliseconds;
    bool ready = false;
    if (!test.Make("workerhangwhole", true, ready, hooks)) {
        SkipWithoutWorker("ShaderWorkerChannel_FailsTheHungBatchThatCannotBeRepeated");
        return;
    }

    REQUIRE(ready);
    RequestBuilder batch;
    REQUIRE(batch.AddJob(ShaderWorkerJobKind::Hold, "TestFormat", ShaderStageCompute, ""));
    REQUIRE(test.Run(batch));
    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::WorkerExited);
    CHECK(test.result.diagnostics.View().Contains("timed out", StringComparison::CaseSensitive));
    CHECK(clock.held == 1 && test.channel.WorkersStarted() == 1);
    RequestBuilder plain;
    REQUIRE(AddMarkedJob(plain, nullptr));
    REQUIRE(test.Run(plain));
    CHECK(test.result.outcome == ShaderWorkerBatchOutcome::Completed &&
          test.channel.WorkersStarted() == 2);
}

TEST(ShaderWorkerChannel_ParentDeathEndsWorkerAndGrandchild) {
    REQUIRE(ParentProbeRegistered);
    char worker[ChannelPathBytes];
    if (!WorkerExecutable(worker)) {
        SkipWithoutWorker("ShaderWorkerChannel_ParentDeathEndsWorkerAndGrandchild");
        return;
    }

    Fixture fixture;
    REQUIRE(fixture.Make("workerparent"));
    char directory[FixturePathBytes];
    REQUIRE(fixture.Child("w", directory, sizeof(directory)));
    char self[ChannelPathBytes];
    usize selfBytes = 0;
    REQUIRE(platform::GetExecutablePath(self, sizeof(self), selfBytes));
    const platform::ProcessArgument arguments[] = {{"--process-probe", 15},
                                                   {"shader-worker-parent", 20},
                                                   {worker, strlen(worker)},
                                                   {directory, strlen(directory)}};
    platform::ProcessStartInfo info;
    info.executable = self;
    info.executableBytes = selfBytes;
    info.arguments = arguments;
    info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
    info.input = platform::ProcessStreamMode::Pipe;
    info.output = platform::ProcessStreamMode::Pipe;
    info.error = platform::ProcessStreamMode::Null;
    platform::Process parent;
    REQUIRE(parent.Start(info));

    // 부모 probe가 워커·손자 PID를 알릴 때까지 읽는다(명시 gate).
    char lines[256] = {};
    usize received = 0;
    while (strstr(lines, "child ") == nullptr || strchr(strstr(lines, "child "), '\n') == nullptr) {
        const platform::FileTransfer read = parent.Read(
            platform::ProcessStream::Output, lines + received, sizeof(lines) - 1 - received);
        REQUIRE(read.status && read.bytes != 0);
        received += read.bytes;
    }

    const uint32 workerId = ReportedId(lines, "worker");
    const uint32 childId = ReportedId(lines, "child");
    REQUIRE(workerId != 0 && childId != 0);
    CHECK(platform::WaitForProcessExit(workerId, 0) == platform::WaitResult::TimedOut);
    CHECK(platform::WaitForProcessExit(childId, 0) == platform::WaitResult::TimedOut);

    // 부모가 스스로 비정상 종료한다(이 시험이 부모를 Terminate하면 job object가 자손을 함께 끝내
    // 저절로 통과한다). 워커·손자가 끝난 뒤에야 부모 Process를 닫는다.
    REQUIRE(parent.WriteInput("x", 1).status);
    REQUIRE(parent.Wait(ExitWaitMilliseconds) == platform::WaitResult::Signaled);
    platform::ProcessExit exit;
    REQUIRE(parent.GetExit(exit));
    CHECK(exit.kind == platform::ProcessExitKind::Exited && exit.code == ParentDiedExit);
    CHECK(platform::WaitForProcessExit(workerId, ExitWaitMilliseconds) ==
          platform::WaitResult::Signaled);
    CHECK(platform::WaitForProcessExit(childId, ExitWaitMilliseconds) ==
          platform::WaitResult::Signaled);
    parent.Close();
}

} // namespace shader_worker_channel_tests_file
