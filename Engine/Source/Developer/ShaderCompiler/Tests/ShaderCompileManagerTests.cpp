#include "ShaderManagerTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/SharedShaderNuggets.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/FileRead.h>
#include <Core/ScopeExit.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <Platform/Process.h>
#include <ShaderCompiler/ShaderCompileCommandlet.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <ShaderCompiler/ShaderLibraryCook.h>
#include <ShaderCompiler/ShaderNugget.h>
#include <ShaderCompiler/ShaderWorkerChannel.h>
#include <ShaderCompilerCommon/ShaderFormatDefinition.h>
#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <Task/WorkerScheduler.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <string.h>

// 셰이더 컴파일 관리자와 shader-compile 명령 시험이다(Docs/Design/ShaderSystem 10절, 11.1절
// SC4·SC11–SC13, SH1d): 너겟 조회 결과 분류, 설정 검사, 다른 PID 작업 디렉터리 정리, 같은 입력의
// 같은 byte(워커 수·묶음 크기·작업 디렉터리와 무관), 찬 캐시(워커 0개), 값 0 없는 Record의
// 재컴파일, 실패 묶음 격리, 진행 계수 정산, 명령 출력·종료 코드·출력 파일 이름, 라이브러리
// 쿠킹(SH2a2 — 거르기·정점 입력 축·개발 전용·코드 중복 제거·파일 이름·다시 쿠킹 Unchanged·같은 이름
// 다른 byte CorruptEntry·job 실패 시 쓰지 않음). 워커가 없거나 도구 저장소가 준비되지 않았으면 그
// 시험만 SKIP이다.
using namespace rocks;

namespace shader_compile_manager_tests_file {

using namespace rocks::shader;
using namespace rocks::shader_source_test;
using namespace rocks::shader_manager_test;

namespace {

bool SameCode(const ShaderCompileJobResult& left, const ShaderCompileJobResult& right) noexcept {
    if (!left.values.Has(ShaderNuggetValue::Code) || !right.values.Has(ShaderNuggetValue::Code)) {
        return false;
    }

    const Array<uint8>& a = left.values.Part(ShaderNuggetValue::Code);
    const Array<uint8>& b = right.values.Part(ShaderNuggetValue::Code);
    return a.Size() == b.Size() && a.Size() > 0 && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

// 오래 걸린 셰이더 줄(ShaderSystem 16.7절 SSD111)을 센다.
class SlowShaderLogCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Info &&
            event.message.Contains(" ms to compile", StringComparison::CaseSensitive)) {
            ++count;
            named += event.message.Contains("CookCompute", StringComparison::CaseSensitive) ? 1 : 0;
        }

        return Result<void>::Success();
    }

    // 모든 줄의 수와 그 가운데 CookCompute의 수다.
    uint32 count = 0;
    uint32 named = 0;
};

// 명령 출력을 모은다.
struct Captured {
    Captured() noexcept : out(TestAllocator()), error(TestAllocator()) {
    }

    static Result<void> Write(void* context, CommandletStream stream, StringView text) noexcept {
        auto& self = *static_cast<Captured*>(context);
        return (stream == CommandletStream::Output ? self.out : self.error).TryAppend(text);
    }

    CommandletOutput Output() noexcept {
        CommandletOutput output;
        output.write = &Write;
        output.context = this;
        return output;
    }

    void Clear() noexcept {
        out.Clear();
        error.Clear();
    }

    String out;
    String error;
};

// 명령을 돌려 종료 코드가 expected인지 본다(다를 때만 출력을 찍는다 — 기대한 실패의 진단은 찍지
// 않는다).
bool RunCommand(Captured& captured, ShaderCompileCommandContext& context, int32 expected,
                std::initializer_list<StringView> args) noexcept {
    captured.Clear();
    CommandletOutput output = captured.Output();
    auto code = RunShaderCompileCommand(&context, Span<const StringView>(args.begin(), args.size()),
                                        output);
    if (!code) {
        CHECK(code);
        return false;
    }

    if (code.Value() != expected) {
        fprintf(stderr, "shader-compile exit %d (expected %d)\nstdout:\n%s\nstderr:\n%s\n",
                code.Value(), expected, captured.out.Data(), captured.error.Data());
    }

    return code.Value() == expected;
}

bool Contains(const String& text, const char* part) noexcept {
    return strstr(text.Data(), part) != nullptr;
}

// 경고 하나씩을 내는 원문이다(ShaderSystem 16.4절 SSD79·SSD80·SSD81 — 도구가 파일 전체를 보고
// 경고하므로 파일을 나눈다): Truncation은 DXC·FXC 모두 경고하는 벡터 암묵 자르기, Pow는 FXC만
// 경고하는 pow 음수 밑(X3571).
constexpr char TruncationSource[] = "float4 PSMain(float4 position : SV_Position) : SV_Target {\n"
                                    "    float2 value = position;\n"
                                    "    return float4(value, 0.0, 1.0);\n"
                                    "}\n";
constexpr char PowSource[] = "float4 PSMain(float4 position : SV_Position) : SV_Target {\n"
                             "    return float4(pow(position.x, position.y), 0.0, 0.0, 1.0);\n"
                             "}\n";
constexpr char TruncationEntry[] = "/Project/Truncation.rsf";
constexpr char PowEntry[] = "/Project/Pow.rsf";
constexpr char TruncationText[] = "truncation";
constexpr char PowWarningCode[] = "X3571";
constexpr char FallbackNote[] = "compiled through the fallback path";

// 묶음 크기 목록이 expected와 같은가다(다르면 찍는다).
bool SameSizes(const Array<uint32>& sizes, std::initializer_list<uint32> expected) noexcept {
    bool same = sizes.Size() == expected.size();
    usize index = 0;
    for (const uint32 size : expected) {
        same = same && index < sizes.Size() && sizes[index] == size;
        ++index;
    }

    if (!same) {
        fprintf(stderr, "batch sizes:");
        for (const uint32 size : sizes) {
            fprintf(stderr, " %u", size);
        }

        fprintf(stderr, "\n");
    }

    return same;
}

} // namespace

// 기본 워커 수와 묶음 분배(16.4절 SSD82 — UE CalculateNumberOfCompilingThreads·NumJobsPerWorker)를
// 시간 없이 결과로 본다.
TEST(ShaderCompileManager_PlansWorkersAndBatchesLikeUe) {
    // 코어 ≤ 4: 코어 - 1(최소 1), ≤ 12: 코어 - 3, 그 위: 코어 - ceil(코어 × 50%).
    const uint32 cores[][2] = {{0, 1},  {1, 1},  {2, 1},  {4, 3},   {5, 2},  {8, 5},
                               {12, 9}, {13, 6}, {16, 8}, {20, 10}, {64, 32}};
    for (const auto& pair : cores) {
        if (DefaultShaderWorkerCount(pair[0]) != pair[1]) {
            fprintf(stderr, "workers for %u cores: %u (expected %u)\n", pair[0],
                    DefaultShaderWorkerCount(pair[0]), pair[1]);
        }

        CHECK(DefaultShaderWorkerCount(pair[0]) == pair[1]);
    }

    constexpr usize SmallSource = 100;
    constexpr usize LargeLimit = usize{4} * 1024 * 1024;
    Array<usize> bytes(TestAllocator());
    Array<uint32> sizes(TestAllocator());
    const auto plan = [&](usize jobs, uint32 workers, uint32 maxJobs, usize maxBytes) noexcept {
        bytes.Clear();
        for (usize index = 0; index < jobs; ++index) {
            REQUIRE(bytes.TryPushBack(SmallSource));
        }

        REQUIRE(PlanShaderBatches(bytes.View(), workers, maxJobs, maxBytes, sizes));
    };

    // 측정한 시작(118 job, 20 코어 → 워커 10): 1회차 10 × 10, 2회차 ceil(18 / 10) = 2 → 2 × 9.
    plan(118, 10, DefaultShaderBatchJobs, LargeLimit);
    CHECK(SameSizes(sizes, {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 2, 2, 2, 2, 2, 2, 2, 2, 2}));
    // 개정 64 전 상한 32·워커 8이어도 job은 워커마다 고르게 간다(ceil(118 / 8) = 15).
    plan(118, 8, 32, LargeLimit);
    CHECK(SameSizes(sizes, {15, 15, 15, 15, 15, 15, 15, 13}));
    // 워커 하나는 상한까지 한 묶음, job이 워커보다 적으면 묶음마다 하나다.
    plan(6, 1, DefaultShaderBatchJobs, LargeLimit);
    CHECK(SameSizes(sizes, {6}));
    plan(3, 10, DefaultShaderBatchJobs, LargeLimit);
    CHECK(SameSizes(sizes, {1, 1, 1}));
    plan(5, 4, DefaultShaderBatchJobs, LargeLimit);
    CHECK(SameSizes(sizes, {2, 2, 1}));
    plan(7, 3, 1, LargeLimit);
    CHECK(SameSizes(sizes, {1, 1, 1, 1, 1, 1, 1}));
    plan(0, 4, DefaultShaderBatchJobs, LargeLimit);
    CHECK(sizes.IsEmpty());

    // 원문 합 상한은 묶음을 일찍 닫고, 상한보다 큰 job도 혼자 들어간다.
    bytes.Clear();
    for (const usize size : {usize{3}, usize{3}, usize{3}, usize{3}}) {
        REQUIRE(bytes.TryPushBack(size));
    }

    REQUIRE(PlanShaderBatches(bytes.View(), 1, DefaultShaderBatchJobs, 7, sizes));
    CHECK(SameSizes(sizes, {2, 2}));
    bytes.Clear();
    for (const usize size : {usize{10}, usize{1}}) {
        REQUIRE(bytes.TryPushBack(size));
    }

    REQUIRE(PlanShaderBatches(bytes.View(), 1, DefaultShaderBatchJobs, 5, sizes));
    CHECK(SameSizes(sizes, {1, 1}));

    // 원문이 큰 것부터이고 같으면 원래 순서다(16.7절 SSD109).
    Array<usize> order(TestAllocator());
    bytes.Clear();
    for (const usize size : {usize{60}, usize{300}, usize{60}, usize{400}, usize{300}}) {
        REQUIRE(bytes.TryPushBack(size * 1024));
    }

    REQUIRE(OrderShaderJobs(bytes.View(), order));
    REQUIRE(order.Size() == 5);
    CHECK(order[0] == 3 && order[1] == 1 && order[2] == 4 && order[3] == 0 && order[4] == 2);
    // 직접광만 한 원문은 기본 상한에서 혼자 묶음이 되고, 작은 원문은 함께 묶인다.
    Array<usize> ordered(TestAllocator());
    for (const usize index : order) {
        REQUIRE(ordered.TryPushBack(bytes[index]));
    }

    REQUIRE(PlanShaderBatches(ordered.View(), 1, DefaultShaderBatchJobs,
                              DefaultShaderBatchSourceBytes, sizes));
    CHECK(SameSizes(sizes, {1, 1, 1, 2}));
    REQUIRE(OrderShaderJobs(Span<const usize>(), order));
    CHECK(order.IsEmpty());

    // 0 인자는 거부한다.
    CHECK(PlanShaderBatches(bytes.View(), 0, 1, 1, sizes).Error() == ErrorCode::InvalidArgument);
    CHECK(PlanShaderBatches(bytes.View(), 1, 0, 1, sizes).Error() == ErrorCode::InvalidArgument);
    CHECK(PlanShaderBatches(bytes.View(), 1, 1, 0, sizes).Error() == ErrorCode::InvalidArgument);
}

// warningsAsErrors(16.4절 SSD79)와 FXC 분류·대체 경로(SSD80·SSD81)를 실제 DXC·FXC로 본다.
TEST(ShaderCompileManager_AppliesWarningsAsErrors) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managerwarnings", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_AppliesWarningsAsErrors: %s\n", skip);
        }

        return;
    }

    REQUIRE(test.fixture.Write("Project/Shaders/Truncation.rsf", TruncationSource));
    REQUIRE(test.fixture.Write("Project/Shaders/Pow.rsf", PowSource));
    ShaderFormatSnapshot d3d11(TestAllocator());
    ShaderFormatSnapshot gles(TestAllocator());
    REQUIRE(LoadShaderFormatSnapshot(ShaderFormatDirectory, "D3D11_SM5", d3d11));
    REQUIRE(LoadShaderFormatSnapshot(ShaderFormatDirectory, "GLES31_PC", gles));
    const ShaderFormatSnapshot* formats[] = {&test.d3d12, &test.vulkan, &gles, &d3d11};
    constexpr usize FormatCount = sizeof(formats) / sizeof(formats[0]);
    constexpr usize D3D11Index = FormatCount - 1;
    // job 배치: 형식마다 (자르기 true, 자르기 false, pow true, pow false).
    constexpr usize JobsPerFormat = 4;
    Array<ShaderCompileJob> jobs(TestAllocator());
    for (const ShaderFormatSnapshot* format : formats) {
        for (usize variant = 0; variant < JobsPerFormat; ++variant) {
            ShaderCompileJob job;
            job.format = format;
            job.entryPath = variant < 2 ? TruncationEntry : PowEntry;
            job.entryPoint = "PSMain";
            job.stage = ShaderStagePixel;
            job.options = DefaultShaderCompileOptions(format->definition);
            job.options.warningsAsErrors = variant % 2 == 0;
            REQUIRE(jobs.TryPushBack(job));
        }
    }

    ShaderCompileManagerConfig config = test.Config("Work");
    ShaderCompileManager manager(config);
    REQUIRE(manager.Start());
    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(manager.Compile(jobs.View(), results));
    REQUIRE(results.Size() == jobs.Size());
    const bool fxc =
        results[D3D11Index * JobsPerFormat].status != ShaderCompileStatus::UnsupportedCapability;
    for (usize format = 0; format < FormatCount; ++format) {
        if (format == D3D11Index && !fxc) {
            printf("[SKIP] ShaderCompileManager_AppliesWarningsAsErrors: FXC is not available on "
                   "this host (D3D11_SM5)\n");
            continue;
        }

        const ShaderCompileJobResult* row = &results[format * JobsPerFormat];
        const StringView idView = formats[format]->definition.Id();
        char id[MaxShaderFormatIdBytes] = {};
        snprintf(id, sizeof(id), "%.*s", static_cast<int>(idView.ByteCount()), idView.Data());
        const bool fxcFormat = format == D3D11Index;
        // 같은 원문·엔트리라도 옵션이 다르면 키가 다르다(키 6행).
        CHECK(row[0].hasKey && row[1].hasKey && !(row[0].key == row[1].key));
        CHECK(!(row[2].key == row[3].key));
        // 자르기 경고: true는 CompileError(D3D11은 FXC → 대체 경로 DXC -WX까지 실패 — 도구
        // 오류가 아니다), false는 성공이고 경고가 진단에 남는다.
        if (row[0].status != ShaderCompileStatus::CompileError ||
            row[1].status != ShaderCompileStatus::Success) {
            fprintf(stderr, "%s truncation: %s / %s\n%s\n%s\n", id,
                    ShaderCompileStatusName(row[0].status), ShaderCompileStatusName(row[1].status),
                    row[0].diagnostics.Data(), row[1].diagnostics.Data());
        }

        CHECK(row[0].status == ShaderCompileStatus::CompileError &&
              Contains(row[0].diagnostics, TruncationText));
        CHECK(row[1].status == ShaderCompileStatus::Success &&
              row[1].values.Has(ShaderNuggetValue::Code) &&
              Contains(row[1].diagnostics, TruncationText) &&
              Contains(row[1].diagnostics, fxcFormat ? "FXC: " : "DXC: "));
        if (fxcFormat) {
            CHECK(Contains(row[0].diagnostics, "FXC: ") &&
                  Contains(row[0].diagnostics, "fallback"));
        }

        // pow: DXC는 경고하지 않는다. FXC 원문 경로는 X3571을 내고, true면 1차 FXC가 경고 오류로
        // 실패해 대체 경로가 성공한다(중간 HLSL의 X3571은 꺼져 있다 — SSD81). 1차 진단은 남는다.
        if (row[2].status != ShaderCompileStatus::Success ||
            row[3].status != ShaderCompileStatus::Success) {
            fprintf(stderr, "%s pow: %s / %s\n%s\n%s\n", id, ShaderCompileStatusName(row[2].status),
                    ShaderCompileStatusName(row[3].status), row[2].diagnostics.Data(),
                    row[3].diagnostics.Data());
        }

        CHECK(row[2].status == ShaderCompileStatus::Success &&
              row[3].status == ShaderCompileStatus::Success);
        if (fxcFormat) {
            CHECK(Contains(row[2].diagnostics, PowWarningCode) &&
                  Contains(row[2].diagnostics, FallbackNote));
            CHECK(Contains(row[3].diagnostics, PowWarningCode) &&
                  !Contains(row[3].diagnostics, FallbackNote));
        } else {
            CHECK(row[2].diagnostics.IsEmpty() && row[3].diagnostics.IsEmpty());
        }
    }
}

TEST(ShaderCompileManager_ClassifiesNuggetResults) {
    NuggetCacheGetResult hit(TestAllocator());
    hit.status = NuggetStatus::Hit;
    auto code = hit.values.TryEmplaceBack(TestAllocator());
    REQUIRE(code);
    code.Value()->id = static_cast<uint32>(ShaderNuggetValue::Code);
    CHECK(ClassifyShaderNuggetGet(hit, false) == ShaderNuggetAction::UseHit);
    CHECK(ClassifyShaderNuggetGet(hit, true) == ShaderNuggetAction::UseHit);

    // 값 0이 없는 적중은 손상이라 다시 컴파일한다.
    NuggetCacheGetResult layoutOnly(TestAllocator());
    layoutOnly.status = NuggetStatus::Hit;
    auto layout = layoutOnly.values.TryEmplaceBack(TestAllocator());
    REQUIRE(layout);
    layout.Value()->id = static_cast<uint32>(ShaderNuggetValue::BindingLayout);
    CHECK(ClassifyShaderNuggetGet(layoutOnly, true) == ShaderNuggetAction::Recompile);

    for (const NuggetStatus status :
         {NuggetStatus::Miss, NuggetStatus::Corrupt, NuggetStatus::DigestChanged,
          NuggetStatus::Dropped, NuggetStatus::Partial, NuggetStatus::Unknown}) {
        NuggetCacheGetResult result(TestAllocator());
        result.status = status;
        CHECK(ClassifyShaderNuggetGet(result, false) == ShaderNuggetAction::Recompile);
        CHECK(ClassifyShaderNuggetGet(result, true) == ShaderNuggetAction::Recompile);
    }

    NuggetCacheGetResult cancelled(TestAllocator());
    cancelled.status = NuggetStatus::Cancelled;
    CHECK(ClassifyShaderNuggetGet(cancelled, true) == ShaderNuggetAction::Cancel);

    // 캐시 실패: required면 job 오류, 아니면 다시 컴파일.
    NuggetCacheGetResult failed(TestAllocator());
    failed.status = NuggetStatus::Miss;
    failed.failed = true;
    CHECK(ClassifyShaderNuggetGet(failed, true) == ShaderNuggetAction::Fail);
    CHECK(ClassifyShaderNuggetGet(failed, false) == ShaderNuggetAction::Recompile);
    CHECK(StringView(ShaderCompileStatusName(ShaderCompileStatus::WorkerFailed)) == "WorkerFailed");
}

TEST(ShaderCompileManager_RejectsIncompleteConfig) {
    ShaderCompileManagerConfig config;
    ShaderCompileManager empty(config);
    CHECK(empty.Start().Error() == ErrorCode::InvalidArgument);
    Array<ShaderCompileJobResult> results(TestAllocator());
    CHECK(empty.Compile(Span<const ShaderCompileJob>(), results).Error() == ErrorCode::StaleHandle);
    ShaderCompileJobResult one(TestAllocator());
    CHECK(empty.CompileNow(ShaderCompileJob{}, one).Error() == ErrorCode::StaleHandle);
    CHECK(empty.Progress().total == 0);
    empty.Shutdown();
}

TEST(ShaderCompileManager_CleansStaleWorkDirectories) {
    Fixture fixture;
    REQUIRE(fixture.Make("managerclean"));
    char own[32];
    snprintf(own, sizeof(own), "Work/%u/old.txt", platform::CurrentProcessId());
    char dead[64];
    snprintf(dead, sizeof(dead), "Work/%s/0/input.1", DeadPidName);
    REQUIRE(fixture.Write(own, "own"));
    REQUIRE(fixture.Write(dead, "dead"));
    REQUIRE(fixture.Write("Work/notpid/keep.txt", "keep"));
    REQUIRE(fixture.Write("Work/12345678901/keep.txt", "too long for a pid"));

    ShaderSourceTree tree(TestAllocator());
    KeyEnv env;
    char work[ManagerPathBytes];
    REQUIRE(fixture.Child("Work", work, sizeof(work)));
    ShaderCompileManagerConfig config;
    config.allocator = &TestAllocator();
    config.tree = &tree;
    config.reflection = env.Reflection();
    // 워커는 첫 묶음에서 띄우므로 Start에는 실행 파일이 없어도 된다.
    config.workerExecutable = "missing-worker";
    config.workRoot = StringView(work);
    config.workerCount = 2;
    ShaderCompileManager manager(config);
    REQUIRE(manager.Start());

    const auto exists = [&](const char* relative, bool directory) noexcept {
        char path[ManagerPathBytes];
        bool found = false;
        SHADER_MANAGER_TEST_REQUIRE(fixture.Child(relative, path, sizeof(path)));
        platform::FileSystem& files = platform::PhysicalFileSystem();
        SHADER_MANAGER_TEST_REQUIRE(directory ? files.DirectoryExists(path, strlen(path), found)
                                              : files.FileExists(path, strlen(path), found));
        return found;
    };
    char deadDirectory[32];
    snprintf(deadDirectory, sizeof(deadDirectory), "Work/%s", DeadPidName);
    CHECK(!exists(deadDirectory, true));
    CHECK(!exists(own, false));
    CHECK(exists("Work/notpid/keep.txt", false));
    CHECK(exists("Work/12345678901/keep.txt", false));
    CHECK(manager.Progress().workersStarted == 0);
    manager.Shutdown();
    // 두 번째 Start는 막는다(이미 시작함은 Shutdown 뒤 다시 된다).
    REQUIRE(manager.Start());
    CHECK(manager.Start().Error() == ErrorCode::AlreadyExists);
}

TEST(ShaderCompileManager_CompilesDeterministically) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managerdeterministic", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_CompilesDeterministically: %s\n", skip);
        }

        return;
    }

    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    // 잘못된 job·전처리 오류도 섞는다(다른 job에 영향이 없다).
    ShaderCompileJob missing = jobs[0];
    missing.entryPath = "/Project/Missing.rsf";
    REQUIRE(jobs.TryPushBack(missing));
    ShaderCompileJob reserved = jobs[0];
    const ShaderDefine reservedDefine{"ROCKS_BACKEND", "1"};
    reserved.defines = Span<const ShaderDefine>(&reservedDefine, 1);
    REQUIRE(jobs.TryPushBack(reserved));

    Array<ShaderCompileJobResult> first(TestAllocator());
    ShaderCompileProgress firstProgress;
    {
        ShaderCompileManagerConfig config = test.Config("WorkA");
        config.workerCount = 1;
        ShaderCompileManager manager(config);
        REQUIRE(manager.Start());
        REQUIRE(manager.Compile(jobs.View(), first));
        firstProgress = manager.Progress();
    }

    REQUIRE(first.Size() == jobs.Size());
    PrintFailures(first, 6);
    for (usize index = 0; index < 6; ++index) {
        CHECK(first[index].status == ShaderCompileStatus::Success && first[index].hasKey &&
              !first[index].cacheHit);
    }

    CHECK(first[6].status == ShaderCompileStatus::PreprocessError &&
          Contains(first[6].diagnostics, "/Project/Missing.rsf"));
    CHECK(first[7].status == ShaderCompileStatus::InvalidJob && !first[7].hasKey);
    // 정의가 다르면 키와 byte가 다르다.
    CHECK(!(first[0].key == first[1].key));
    CHECK(!SameCode(first[0], first[1]));
    CHECK(firstProgress.total == 8 && firstProgress.completed == 6 && firstProgress.failed == 2 &&
          firstProgress.cacheHits == 0 && firstProgress.provisional == 0 &&
          firstProgress.batches == 1 && firstProgress.workersStarted == 1);

    // 워커 수·묶음 크기·작업 디렉터리를 바꿔도 같은 byte다.
    Array<ShaderCompileJobResult> second(TestAllocator());
    ShaderCompileProgress secondProgress;
    {
        ShaderCompileManagerConfig config = test.Config("WorkB");
        config.workerCount = 3;
        config.maxBatchJobs = 1;
        ShaderCompileManager manager(config);
        REQUIRE(manager.Start());
        REQUIRE(manager.Compile(jobs.View(), second));
        // 두 번째 Compile은 계수에 더한다.
        Array<ShaderCompileJobResult> again(TestAllocator());
        REQUIRE(manager.Compile(Span<const ShaderCompileJob>(jobs.Data(), 1), again));
        CHECK(again[0].status == ShaderCompileStatus::Success && SameCode(again[0], first[0]));
        secondProgress = manager.Progress();
    }

    for (usize index = 0; index < 6; ++index) {
        CHECK(second[index].key == first[index].key);
        CHECK(SameCode(second[index], first[index]));
    }

    // 실패와 진단도 배분과 무관하게 job 순서로 같다.
    REQUIRE(second.Size() == first.Size());
    for (usize index = 0; index < first.Size(); ++index) {
        CHECK(second[index].status == first[index].status);
        CHECK(second[index].diagnostics.View() == first[index].diagnostics.View());
    }

    CHECK(secondProgress.total == 9 && secondProgress.completed == 7 &&
          secondProgress.failed == 2 && secondProgress.provisional == 0 &&
          secondProgress.batches == 7 && secondProgress.workersStarted == 3);
}

TEST(ShaderCompileManager_UsesWarmNuggetCache) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managercache", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_UsesWarmNuggetCache: %s\n", skip);
        }

        return;
    }

    REQUIRE(test.fixture.Write("Project/Config/AssetNuggets.json5", NuggetSettings));
    char project[ManagerPathBytes];
    REQUIRE(test.fixture.Child("Project", project, sizeof(project)));
    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    NuggetSystemClock clock;
    WorkerScheduler scheduler(TestAllocator());
    REQUIRE(scheduler.Start(WorkerSchedulerConfig{2}));

    Array<ShaderCompileJobResult> cold(TestAllocator());
    Array<ShaderCompileJobResult> warm(TestAllocator());
    for (const bool second : {false, true}) {
        NuggetCache cache(TestAllocator(), platform::PhysicalFileSystem(), clock);
        REQUIRE(OpenShaderNuggetCache(cache, TestAllocator(), platform::PhysicalFileSystem(),
                                      StringView(project), nullptr));
        ShaderCompileManagerConfig config = test.Config("Work");
        config.cache = &cache;
        config.scheduler = &scheduler;
        config.workerCount = 2;
        ShaderCompileManager manager(config);
        REQUIRE(manager.Start());
        Array<ShaderCompileJobResult>& results = second ? warm : cold;
        REQUIRE(manager.Compile(jobs.View(), results));
        PrintFailures(results, results.Size());
        const ShaderCompileProgress progress = manager.Progress();
        for (usize index = 0; index < jobs.Size(); ++index) {
            CHECK(results[index].status == ShaderCompileStatus::Success &&
                  results[index].cacheHit == second);
        }

        if (second) {
            // 찬 캐시는 워커를 띄우지 않는다.
            CHECK(progress.cacheHits == jobs.Size() && progress.workersStarted == 0 &&
                  progress.batches == 0 && progress.completed == jobs.Size());
            // CompileNow(동기 Get·Put): 적중과 새 job.
            ShaderCompileJobResult now(TestAllocator());
            REQUIRE(manager.CompileNow(jobs[0], now));
            CHECK(now.status == ShaderCompileStatus::Success && now.cacheHit &&
                  SameCode(now, cold[0]));
            ShaderCompileJob fresh = jobs[0];
            const ShaderDefine scale{"SCALE", "7"};
            fresh.defines = Span<const ShaderDefine>(&scale, 1);
            REQUIRE(manager.CompileNow(fresh, now));
            CHECK(now.status == ShaderCompileStatus::Success && !now.cacheHit);
            CHECK(manager.Progress().workersStarted == 1);
        } else {
            CHECK(progress.cacheHits == 0 && progress.conflicts == 0 &&
                  progress.completed == jobs.Size());
        }

        manager.Shutdown();
        cache.Shutdown(0);
    }

    for (usize index = 0; index < jobs.Size(); ++index) {
        CHECK(warm[index].key == cold[index].key && SameCode(warm[index], cold[index]));
    }

    // 값 0이 없는 Record는 손상이라 다시 컴파일한다(같은 세대의 다른 캐시 root에 같은 키로 둔다).
    REQUIRE(test.fixture.Write("Other/Config/AssetNuggets.json5", NuggetSettings));
    char other[ManagerPathBytes];
    REQUIRE(test.fixture.Child("Other", other, sizeof(other)));
    NuggetCache cache(TestAllocator(), platform::PhysicalFileSystem(), clock);
    REQUIRE(OpenShaderNuggetCache(cache, TestAllocator(), platform::PhysicalFileSystem(),
                                  StringView(other), nullptr));
    Array<NuggetValue> layoutOnly(TestAllocator());
    auto layout = layoutOnly.TryEmplaceBack(TestAllocator());
    REQUIRE(layout);
    layout.Value()->id = static_cast<uint32>(ShaderNuggetValue::BindingLayout);
    REQUIRE(layout.Value()->bytes.TryPushBack(uint8{1}));
    NuggetCachePut put;
    put.bucket = NuggetBucketShader;
    put.key = cold[0].key;
    put.values = layoutOnly.View();
    CHECK(cache.Put(put).status == NuggetStatus::Stored);
    {
        ShaderCompileManagerConfig config = test.Config("WorkOther");
        config.cache = &cache;
        config.workerCount = 1;
        ShaderCompileManager manager(config);
        REQUIRE(manager.Start());
        ShaderCompileJobResult result(TestAllocator());
        REQUIRE(manager.CompileNow(jobs[0], result));
        CHECK(result.status == ShaderCompileStatus::Success && !result.cacheHit &&
              SameCode(result, cold[0]));
        const ShaderCompileProgress progress = manager.Progress();
        // 같은 키에 다른 값을 게시하려 해서 Conflict(결정성 위반 통계)다.
        CHECK(progress.corruptHits == 1 && progress.conflicts == 1);
        CHECK(Contains(result.diagnostics, "nugget conflict"));
    }

    cache.Shutdown(0);
    REQUIRE(scheduler.Shutdown());
}

// 프로젝트 둘(worktree 둘)이 셰이더 폴더를 함께 쓰면 둘째는 워커를 띄우지 않고 모두 적중하며 코드가
// 같다(Docs/Design/AssetSystem 9.2.7절).
TEST(ShaderCompileManager_SharesCompiledShadersBetweenProjects) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managershared", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_SharesCompiledShadersBetweenProjects: %s\n", skip);
        }

        return;
    }

    char shared[ManagerPathBytes];
    REQUIRE(test.fixture.Child("Shared", shared, sizeof(shared)));
    static char working[32 * 1024];
    usize workingBytes = 0;
    REQUIRE(platform::GetStandardDirectory(platform::StandardDirectory::Working, working,
                                           sizeof(working), workingBytes));
    auto folder =
        Path::MakeAbsolute(TestAllocator(), StringView(working, workingBytes), StringView(shared));
    REQUIRE(folder.IsOk());
    REQUIRE(SetSharedShaderNuggetPath(folder.Value().View()));
    ROCKS_ON_SCOPE_EXIT {
        (void)SetSharedShaderNuggetPath(StringView());
    };
    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    NuggetSystemClock clock;
    WorkerScheduler scheduler(TestAllocator());
    REQUIRE(scheduler.Start(WorkerSchedulerConfig{2}));
    Array<ShaderCompileJobResult> results[2] = {Array<ShaderCompileJobResult>(TestAllocator()),
                                                Array<ShaderCompileJobResult>(TestAllocator())};
    const char* const projects[2] = {"First", "Second"};
    for (usize at = 0; at < 2; ++at) {
        char settings[ManagerPathBytes];
        snprintf(settings, sizeof(settings), "%s/Config/AssetNuggets.json5", projects[at]);
        REQUIRE(test.fixture.Write(settings, NuggetSettings));
        char project[ManagerPathBytes];
        REQUIRE(test.fixture.Child(projects[at], project, sizeof(project)));
        NuggetCache cache(TestAllocator(), platform::PhysicalFileSystem(), clock);
        REQUIRE(OpenShaderNuggetCache(cache, TestAllocator(), platform::PhysicalFileSystem(),
                                      StringView(project), nullptr));
        CHECK(cache.HasSharedShaders());
        ShaderCompileManagerConfig config = test.Config(at == 0 ? "WorkFirst" : "WorkSecond");
        config.cache = &cache;
        config.scheduler = &scheduler;
        config.workerCount = 2;
        ShaderCompileManager manager(config);
        REQUIRE(manager.Start());
        REQUIRE(manager.Compile(jobs.View(), results[at]));
        PrintFailures(results[at], results[at].Size());
        const ShaderCompileProgress progress = manager.Progress();
        CHECK(progress.cacheHits == (at == 0 ? 0 : jobs.Size()) && progress.conflicts == 0);
        CHECK((progress.workersStarted == 0) == (at == 1));
        manager.Shutdown();
        cache.Shutdown(0);
    }

    for (usize index = 0; index < jobs.Size(); ++index) {
        CHECK(results[1][index].status == ShaderCompileStatus::Success);
        CHECK(results[1][index].key == results[0][index].key &&
              SameCode(results[1][index], results[0][index]));
    }

    REQUIRE(scheduler.Shutdown());
}

// 스케줄러가 꽉 차 일괄 요청 항목을 하나도 받지 못해도(한 자리를 완료 이벤트가 쓴다) 모든 결과를
// 저장하고 모두 적중한다. 받지 못한 항목을 미적중으로 읽으면 실행마다 다시 컴파일한다(10절 개정
// 90).
TEST(ShaderCompileManager_UsesTheNuggetCacheWhenTheSchedulerIsFull) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managerfull", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_UsesTheNuggetCacheWhenTheSchedulerIsFull: %s\n",
                   skip);
        }

        return;
    }

    REQUIRE(test.fixture.Write("Project/Config/AssetNuggets.json5", NuggetSettings));
    char project[ManagerPathBytes];
    REQUIRE(test.fixture.Child("Project", project, sizeof(project)));
    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    NuggetSystemClock clock;
    WorkerScheduler scheduler(TestAllocator());
    WorkerSchedulerConfig schedulerConfig;
    schedulerConfig.maxInFlight = 1;
    REQUIRE(scheduler.Start(schedulerConfig));

    for (const bool second : {false, true}) {
        NuggetCache cache(TestAllocator(), platform::PhysicalFileSystem(), clock);
        REQUIRE(OpenShaderNuggetCache(cache, TestAllocator(), platform::PhysicalFileSystem(),
                                      StringView(project), nullptr));
        ShaderCompileManagerConfig config = test.Config("WorkFull");
        config.cache = &cache;
        config.scheduler = &scheduler;
        config.workerCount = 1;
        ShaderCompileManager manager(config);
        REQUIRE(manager.Start());
        Array<ShaderCompileJobResult> results(TestAllocator());
        REQUIRE(manager.Compile(jobs.View(), results));
        PrintFailures(results, results.Size());
        for (usize index = 0; index < jobs.Size(); ++index) {
            CHECK(results[index].status == ShaderCompileStatus::Success &&
                  results[index].cacheHit == second);
        }

        const ShaderCompileProgress progress = manager.Progress();
        CHECK(progress.cacheHits == (second ? jobs.Size() : 0) &&
              (!second || progress.batches == 0) && progress.conflicts == 0);
        manager.Shutdown();
        cache.Shutdown(0);
    }

    REQUIRE(scheduler.Shutdown());
}

// 붙든 워커를 푸는 gate다. sink가 나머지 job의 완료(잠정 완료 포함)를 다 받으면 풀린다.
struct HeldUntilOthersFinish {
    // 풀리지 않는 경우(남은 묶음이 붙든 채널에 갇힘)를 실패로 드러내는 상한이다. 정상 경로는
    // 완료 이벤트로 바로 풀린다.
    static constexpr uint32 GiveUpMilliseconds = 120'000;

    explicit HeldUntilOthersFinish(uint64 others) noexcept : others(others) {
    }

    static void Finished(void* context, uint64 jobs) noexcept {
        auto& self = *static_cast<HeldUntilOthersFinish*>(context);
        if (self.finished.FetchAdd<platform::MemoryOrder::AcquireRelease>(jobs) + jobs >=
            self.others) {
            self.done.Signal();
        }
    }

    static ShaderWorkerHeldAction Held(void* context, uint32, uint32, Span<const uint32>) noexcept {
        auto& self = *static_cast<HeldUntilOthersFinish*>(context);
        if (self.done.Wait(GiveUpMilliseconds) != platform::WaitResult::Signaled) {
            self.gaveUp.Store<platform::MemoryOrder::Release>(1u);
        }

        return ShaderWorkerHeldAction::Release;
    }

    const uint64 others;
    platform::Atomic<uint64> finished{0};
    platform::Atomic<uint32> gaveUp{0};
    platform::ManualResetEvent done;
};

// 워커 하나가 오래 걸리는 묶음을 도는 동안 나머지 워커가 남은 묶음을 모두 끝낸다(16.7절 SSD108).
// 결과는 붙들지 않은 실행과 같다.
TEST(ShaderCompileManager_FreeWorkersTakeTheRemainingBatches) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managershare", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_FreeWorkersTakeTheRemainingBatches: %s\n", skip);
        }

        return;
    }

    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    Array<ShaderCompileJobResult> expected(TestAllocator());
    {
        ShaderCompileManagerConfig config = test.Config("WorkPlain");
        config.workerCount = 1;
        ShaderCompileManager manager(config);
        REQUIRE(manager.Start());
        REQUIRE(manager.Compile(jobs.View(), expected));
    }

    // 붙들 job을 어디에 두어도 같다(보내는 순서의 앞과 뒤).
    for (const usize heldJob : {usize{0}, jobs.Size() - 1}) {
        Array<ShaderCompileJob> mixed(TestAllocator());
        REQUIRE(mixed.TryAppend(jobs.View()));
        mixed[heldJob].testHook = ShaderWorkerJobKind::Hold;
        HeldUntilOthersFinish gate(jobs.Size() - 1);
        ShaderCompileManagerConfig config = test.Config("WorkHeld");
        config.workerCount = 2;
        config.maxBatchJobs = 1;
        config.testHooks = true;
        config.channelHooks.held = &HeldUntilOthersFinish::Held;
        config.channelHooks.context = &gate;
        ShaderCompileManager manager(config);
        REQUIRE(manager.Start());
        ShaderCompileProgressSink sink;
        sink.finished = &HeldUntilOthersFinish::Finished;
        sink.context = &gate;
        ShaderCompileControl control;
        control.sinks = Span<const ShaderCompileProgressSink>(&sink, 1);
        Array<ShaderCompileJobResult> results(TestAllocator());
        REQUIRE(manager.Compile(mixed.View(), results, control));
        CHECK(gate.gaveUp.Load<platform::MemoryOrder::Acquire>() == 0u);
        REQUIRE(results.Size() == jobs.Size());
        for (usize index = 0; index < jobs.Size(); ++index) {
            if (index != heldJob) {
                CHECK(results[index].status == ShaderCompileStatus::Success &&
                      SameCode(results[index], expected[index]) &&
                      results[index].diagnostics.View() == expected[index].diagnostics.View());
            }
        }

        CHECK(manager.Progress().workersStarted == 2 && manager.Progress().batches == jobs.Size());
    }
}

// 붙든 워커를 푸는 gate다. 나머지 job이 모두 너겟 캐시에 들어가면 풀리고, 풀기 전에 캐시에서 그
// 값을 확인한다.
struct HeldUntilOthersStored {
    // 저장이 Compile 끝으로 밀렸을 때 멈추지 않고 실패로 드러내는 상한이다.
    static constexpr uint32 GiveUpMilliseconds = 120'000;

    HeldUntilOthersStored(NuggetCache& cache, Span<const ShaderCompileJobResult> expected,
                          usize heldJob) noexcept
        : cache(cache), expected(expected), heldJob(heldJob) {
    }

    static void Stored(void* context, usize jobs) noexcept {
        auto& self = *static_cast<HeldUntilOthersStored*>(context);
        self.stored += jobs;
        if (self.stored >= self.expected.Size() - 1) {
            self.done.Signal();
        }
    }

    static ShaderWorkerHeldAction Held(void* context, uint32, uint32, Span<const uint32>) noexcept {
        auto& self = *static_cast<HeldUntilOthersStored*>(context);
        if (self.done.Wait(GiveUpMilliseconds) == platform::WaitResult::Signaled) {
            for (usize index = 0; index < self.expected.Size(); ++index) {
                NuggetCacheGet get;
                get.bucket = NuggetBucketShader;
                get.key = self.expected[index].key;
                const bool isHit = self.cache.Get(get).status == NuggetStatus::Hit;
                self.hits += isHit ? 1u : 0u;
                self.heldHit = self.heldHit || (isHit && index == self.heldJob);
            }
        }

        return ShaderWorkerHeldAction::Release;
    }

    NuggetCache& cache;
    Span<const ShaderCompileJobResult> expected;
    const usize heldJob;
    // 저장한 job 수다(Compile을 부른 스레드만 쓴다).
    usize stored = 0;
    // 붙든 동안 캐시에 있던 결과 수다(채널 스레드가 쓰고 Compile 뒤에 읽는다).
    usize hits = 0;
    bool heldHit = false;
    platform::ManualResetEvent done;
};

// 묶음 하나가 아직 도는 동안 먼저 끝난 묶음의 결과가 캐시에 들어가 있다(16.7절 SSD110). 그래서
// 도중에 프로세스가 죽어도 끝난 셰이더는 남는다.
TEST(ShaderCompileManager_StoresFinishedBatchesWhileOthersRun) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managerstore", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_StoresFinishedBatchesWhileOthersRun: %s\n", skip);
        }

        return;
    }

    REQUIRE(test.fixture.Write("Project/Config/AssetNuggets.json5", NuggetSettings));
    char project[ManagerPathBytes];
    REQUIRE(test.fixture.Child("Project", project, sizeof(project)));
    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    NuggetSystemClock clock;
    NuggetCache cache(TestAllocator(), platform::PhysicalFileSystem(), clock);
    REQUIRE(OpenShaderNuggetCache(cache, TestAllocator(), platform::PhysicalFileSystem(),
                                  StringView(project), nullptr));
    WorkerScheduler scheduler(TestAllocator());
    REQUIRE(scheduler.Start(WorkerSchedulerConfig{2}));
    // 키와 비교할 코드를 다른 캐시로 한 번 컴파일해 얻는다.
    Array<ShaderCompileJobResult> expected(TestAllocator());
    REQUIRE(test.fixture.Write("Other/Config/AssetNuggets.json5", NuggetSettings));
    char other[ManagerPathBytes];
    REQUIRE(test.fixture.Child("Other", other, sizeof(other)));
    {
        NuggetCache plain(TestAllocator(), platform::PhysicalFileSystem(), clock);
        REQUIRE(OpenShaderNuggetCache(plain, TestAllocator(), platform::PhysicalFileSystem(),
                                      StringView(other), nullptr));
        ShaderCompileManagerConfig config = test.Config("WorkPlain");
        config.cache = &plain;
        config.workerCount = 1;
        ShaderCompileManager manager(config);
        REQUIRE(manager.Start());
        REQUIRE(manager.Compile(jobs.View(), expected));
        manager.Shutdown();
        plain.Shutdown(0);
    }

    // 묶음 하나를 붙든다. 모든 묶음이 끝난 뒤에 저장하면 gate가 풀리지 않는다.
    constexpr usize HeldJob = 0;
    jobs[HeldJob].testHook = ShaderWorkerJobKind::Hold;
    HeldUntilOthersStored gate(cache, expected.View(), HeldJob);
    ShaderCompileManagerConfig config = test.Config("WorkHeld");
    config.cache = &cache;
    config.scheduler = &scheduler;
    config.workerCount = 2;
    config.maxBatchJobs = 1;
    config.testHooks = true;
    config.channelHooks.held = &HeldUntilOthersStored::Held;
    config.channelHooks.context = &gate;
    config.hooks.stored = &HeldUntilOthersStored::Stored;
    config.hooks.context = &gate;
    ShaderCompileManager manager(config);
    REQUIRE(manager.Start());
    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(manager.Compile(jobs.View(), results));
    REQUIRE(results.Size() == expected.Size());
    // 붙든 job만 빼고 모두 캐시에 있었다.
    CHECK(gate.hits == jobs.Size() - 1 && !gate.heldHit);
    for (usize index = 0; index < jobs.Size(); ++index) {
        if (index != HeldJob) {
            CHECK(results[index].status == ShaderCompileStatus::Success &&
                  !results[index].cacheHit && SameCode(results[index], expected[index]));
        }
    }

    manager.Shutdown();
    cache.Shutdown(0);
    REQUIRE(scheduler.Shutdown());
}

// 키가 같은 job의 수와 워커 시간을 센다(16.8절 SSD116의 측정). 다른 Compile의 job과는 겹치지
// 않는다.
TEST(ShaderCompileManager_CountsJobsWithTheSameInput) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managerduplicate", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_CountsJobsWithTheSameInput: %s\n", skip);
        }

        return;
    }

    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    ShaderCompileManagerConfig config = test.Config("Work");
    config.workerCount = 1;
    ShaderCompileManager manager(config);
    REQUIRE(manager.Start());
    const ShaderCompileJob repeated[] = {jobs[0], jobs[1], jobs[0], jobs[0]};
    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(manager.Compile(Span<const ShaderCompileJob>(repeated), results));
    REQUIRE(results.Size() == 4);
    CHECK(results[0].key == results[2].key && SameCode(results[0], results[2]));
    const ShaderCompileProgress first = manager.Progress();
    CHECK(first.duplicates == 2 && first.duplicateNanoseconds == results[2].compileNanoseconds +
                                                                     results[3].compileNanoseconds);
    REQUIRE(manager.Compile(Span<const ShaderCompileJob>(repeated, 2), results));
    CHECK(manager.Progress().duplicates == first.duplicates);
}

// 작은 컴파일을 되풀이해도 이미 띄운 워커를 다시 쓴다(번호가 작은 빈 채널 — 16.7절 SSD108).
TEST(ShaderCompileManager_ReusesTheStartedWorker) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managerreuse", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_ReusesTheStartedWorker: %s\n", skip);
        }

        return;
    }

    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    ShaderCompileManagerConfig config = test.Config("Work");
    config.workerCount = 3;
    ShaderCompileManager manager(config);
    REQUIRE(manager.Start());
    for (usize index = 0; index < jobs.Size(); ++index) {
        ShaderCompileJobResult result(TestAllocator());
        REQUIRE(manager.CompileNow(jobs[index], result));
        CHECK(result.status == ShaderCompileStatus::Success);
    }

    CHECK(manager.Progress().workersStarted == 1 && manager.Progress().batches == jobs.Size());
}

TEST(ShaderCompileManager_IsolatesFailingBatch) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managerisolate", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_IsolatesFailingBatch: %s\n", skip);
        }

        return;
    }

    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    // 원문 크기가 같은 둘째 job이 뒤에 오므로 죽은 워커 뒤에 묶음이 늘 남는다.
    jobs[0].testHook = ShaderWorkerJobKind::Crash;
    ShaderCompileManagerConfig config = test.Config("Work");
    config.workerCount = 1;
    config.maxBatchJobs = 1;
    config.testHooks = true;
    ShaderCompileManager manager(config);
    REQUIRE(manager.Start());
    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(manager.Compile(jobs.View(), results));
    for (usize index = 0; index < jobs.Size(); ++index) {
        if (index == 0) {
            CHECK(results[index].status == ShaderCompileStatus::WorkerFailed &&
                  !results[index].diagnostics.IsEmpty() &&
                  !results[index].values.Has(ShaderNuggetValue::Code));
        } else {
            CHECK(results[index].status == ShaderCompileStatus::Success);
        }
    }

    // 충돌한 워커를 다음 묶음에서 다시 띄웠다.
    const ShaderCompileProgress progress = manager.Progress();
    CHECK(progress.workersStarted == 2 && progress.failed == 1 &&
          progress.completed == jobs.Size() - 1 && progress.provisional == 0);

    // hook job은 hook 워커에만 간다.
    ShaderCompileManagerConfig plain = test.Config("WorkPlain");
    ShaderCompileManager refusing(plain);
    REQUIRE(refusing.Start());
    ShaderCompileJobResult refused(TestAllocator());
    REQUIRE(refusing.CompileNow(jobs[0], refused));
    CHECK(refused.status == ShaderCompileStatus::InvalidJob);
}

// 묶음에서는 죽고 혼자서는 성공한 job의 Warning을 모은다(16.8절 SSD114).
class RecoveredLogCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            event.message.Contains("the retry succeeded", StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

// 셰이더가 워커를 죽이면 그 셰이더만 실패하고 이름이 진단에 남는다. 실패 목록과 나머지 결과는 워커
// 수와 묶음 크기에 상관없이 같다(16.8절 SSD114).
TEST(ShaderCompileManager_FailsOnlyTheShaderThatKillsTheWorker) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managerculprit", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_FailsOnlyTheShaderThatKillsTheWorker: %s\n", skip);
        }

        return;
    }

    constexpr usize ShaderCount = 6;
    constexpr usize Culprits[] = {1, 4};
    constexpr usize BatchOnly = 3;
    char paths[ShaderCount][64];
    char entries[ShaderCount][32];
    Array<ShaderCompileJob> jobs(TestAllocator());
    for (usize index = 0; index < ShaderCount; ++index) {
        const bool culprit = index == Culprits[0] || index == Culprits[1];
        const char* marker = culprit              ? worker_test_marker::Crash
                             : index == BatchOnly ? worker_test_marker::CrashInBatch
                                                  : "RocksTestWorkerPlain";
        char source[512];
        char file[64];
        snprintf(entries[index], sizeof(entries[index]), "Shader%zuMain", index);
        snprintf(paths[index], sizeof(paths[index]), "/Project/Culprit%zu.rsf", index);
        snprintf(file, sizeof(file), "Project/Shaders/Culprit%zu.rsf", index);
        snprintf(source, sizeof(source),
                 "static const float %s = %zu.0;\n"
                 "float4 %s(float4 position : SV_Position) : SV_Target {\n"
                 "    return position * %s;\n}\n",
                 marker, index + 1, entries[index], marker);
        REQUIRE(test.fixture.Write(file, source));
        ShaderCompileJob job;
        job.format = &test.vulkan;
        job.entryPath = paths[index];
        job.entryPoint = entries[index];
        job.stage = ShaderStagePixel;
        job.options = DefaultShaderCompileOptions(test.vulkan.definition);
        REQUIRE(jobs.TryPushBack(job));
    }

    for (const uint32 workers : {1u, 3u}) {
        for (const uint32 batchJobs : {1u, 32u}) {
            RecoveredLogCapture recovered;
            LogSystemConfig logConfig;
            logConfig.mode = LogMode::Manual;
            LogSystem logs(TestAllocator(), logConfig);
            REQUIRE(logs.Start());
            REQUIRE(logs.AddSink(recovered));
            LogInstallScope installed(logs);
            char work[32];
            snprintf(work, sizeof(work), "Work%u-%u", workers, batchJobs);
            ShaderCompileManagerConfig config = test.Config(work);
            config.workerCount = workers;
            config.maxBatchJobs = batchJobs;
            config.testHooks = true;
            ShaderCompileManager manager(config);
            REQUIRE(manager.Start());
            Array<ShaderCompileJobResult> results(TestAllocator());
            REQUIRE(manager.Compile(jobs.View(), results));
            REQUIRE(results.Size() == ShaderCount);
            for (usize index = 0; index < ShaderCount; ++index) {
                const bool culprit = index == Culprits[0] || index == Culprits[1];
                CHECK(results[index].status ==
                      (culprit ? ShaderCompileStatus::WorkerFailed : ShaderCompileStatus::Success));
                CHECK(results[index].values.Has(ShaderNuggetValue::Code) == !culprit);
                CHECK(!culprit || Contains(results[index].diagnostics, entries[index]));
            }

            const ShaderCompileProgress progress = manager.Progress();
            CHECK(progress.failed == 2 && progress.completed == ShaderCount - 2 &&
                  progress.provisional == 0);
            manager.Shutdown();
            REQUIRE(logs.Flush());
            // 워커 하나에 큰 묶음이면 여섯이 한 묶음이라 BatchOnly가 죽었다가 살아난다.
            CHECK(batchJobs != 1 || recovered.count == 0);
            CHECK(workers != 1 || batchJobs == 1 || recovered.count == 1);
        }
    }
}

// 병렬 준비(ShaderSystem 16.6절 SSD94): scheduler가 있으면 job 준비를 ParallelFor로 나눈다. 실패가
// 섞여도 결과·진단·키·계수가 호출 스레드 혼자 준비한 것과 같다.
TEST(ShaderCompileManager_PreparesInParallelLikeSerial) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("managerparallel", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileManager_PreparesInParallelLikeSerial: %s\n", skip);
        }

        return;
    }

    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    REQUIRE(jobs.Size() >= 5);
    jobs[1].entryPath = "/Project/Missing.rsf";
    jobs[4].entryPoint = StringView();
    WorkerScheduler scheduler(TestAllocator());
    REQUIRE(scheduler.Start(WorkerSchedulerConfig{4}));

    Array<ShaderCompileJobResult> serial(TestAllocator());
    Array<ShaderCompileJobResult> parallel(TestAllocator());
    for (const bool useScheduler : {false, true}) {
        ShaderCompileManagerConfig config =
            test.Config(useScheduler ? "WorkParallel" : "WorkSerial");
        config.scheduler = useScheduler ? &scheduler : nullptr;
        config.workerCount = 2;
        ShaderCompileManager manager(config);
        REQUIRE(manager.Start());
        Array<ShaderCompileJobResult>& results = useScheduler ? parallel : serial;
        REQUIRE(manager.Compile(jobs.View(), results));
        const ShaderCompileProgress progress = manager.Progress();
        CHECK(progress.total == jobs.Size() && progress.failed == 2 &&
              progress.completed == jobs.Size() - 2 && progress.provisional == 0);
    }

    for (usize index = 0; index < jobs.Size(); ++index) {
        const ShaderCompileJobResult& left = serial[index];
        const ShaderCompileJobResult& right = parallel[index];
        CHECK(left.status == right.status && left.hasKey == right.hasKey &&
              left.diagnostics.View() == right.diagnostics.View());
        if (left.hasKey && right.hasKey) {
            CHECK(left.key == right.key);
        }
    }

    CHECK(parallel[1].status == ShaderCompileStatus::PreprocessError);
    CHECK(parallel[4].status == ShaderCompileStatus::InvalidJob);
    CHECK(parallel[0].status == ShaderCompileStatus::Success &&
          parallel[5].status == ShaderCompileStatus::Success);
    (void)scheduler.Shutdown();
}

TEST(ShaderCompileCommand_ReportsJobsAndWritesOutputs) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("compilecommand", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderCompileCommand_ReportsJobsAndWritesOutputs: %s\n", skip);
        }

        return;
    }

    char project[ManagerPathBytes];
    char projectOption[ManagerPathBytes + 16];
    char outOption[ManagerPathBytes + 16];
    REQUIRE(test.fixture.Child("Project", project, sizeof(project)));
    snprintf(projectOption, sizeof(projectOption), "--project=%s", project);
    snprintf(outOption, sizeof(outOption), "--out=%s/Out", test.fixture.Path());
    ShaderCompileCommandContext context;
    context.allocator = &TestAllocator();
    context.workerExecutable = StringView(test.worker);
    Captured captured;

    // 사용법 오류는 2다.
    CHECK(RunCommand(captured, context, 2, {}));
    CHECK(Contains(captured.error, "usage: shader-compile"));
    CHECK(RunCommand(captured, context, 2, {"/Project/Test.rsf:CSMain"}));
    CHECK(RunCommand(captured, context, 2, {"/Project/Test.rsf:CSMain:geometry"}));
    CHECK(RunCommand(captured, context, 2, {"--bogus=1", "/Project/Test.rsf:CSMain:compute"}));
    CHECK(RunCommand(captured, context, 2, {"--workers=0", "/Project/Test.rsf:CSMain:compute"}));
    CHECK(RunCommand(
        captured, context, 2,
        {"--source-layout=short", "--format=D3D12_SM6", "/Project/Test.rsf:CSMain:compute"}));
    CHECK(Contains(captured.error, "--source-layout is compact or lines"));
    CHECK(RunCommand(captured, context, 0, {"--help"}));
    CHECK(Contains(captured.out, "usage: shader-compile"));

    const StringView compute = "/Project/Test.rsf:CSMain:compute";
    const StringView pixel = "/Project/Test.rsf:PSMain:pixel";
    CHECK(RunCommand(captured, context, 0,
                     {StringView(projectOption), "--format=D3D12_SM6", "--format=VULKAN_SM5",
                      "--define=SCALE=2", StringView(outOption), compute, pixel}));
    CHECK(Contains(captured.out, "shader-compile: D3D12_SM6 /Project/Test.rsf:CSMain:compute "));
    CHECK(Contains(captured.out, " miss Success "));
    CHECK(
        Contains(captured.out,
                 "shader-compile: jobs 4 completed 4 failed 0 cancelled 0 cache-hits 0 workers "));
    const char* const files[] = {"Out/D3D12_SM6/+Project+Test.rsf.CSMain.compute.dxil",
                                 "Out/D3D12_SM6/+Project+Test.rsf.PSMain.pixel.dxil",
                                 "Out/VULKAN_SM5/+Project+Test.rsf.CSMain.compute.spv",
                                 "Out/VULKAN_SM5/+Project+Test.rsf.PSMain.pixel.spv"};
    for (const char* relative : files) {
        char path[ManagerPathBytes];
        bool exists = false;
        REQUIRE(test.fixture.Child(relative, path, sizeof(path)));
        REQUIRE(platform::PhysicalFileSystem().FileExists(path, strlen(path), exists));
        CHECK(exists);
    }

    // 두 번째는 너겟 적중이고 워커를 띄우지 않는다(작업 디렉터리는 project 아래다).
    CHECK(
        RunCommand(captured, context, 0,
                   {StringView(projectOption), "--format=D3D12_SM6", "--define=SCALE=2", compute}));
    CHECK(Contains(captured.out, " hit Success"));
    CHECK(Contains(captured.out, "cache-hits 1 workers 0 batches 0"));
    // 기본 꼴은 compact이고, lines는 글이 달라 키가 다르다(16.10절 SSD124).
    CHECK(RunCommand(captured, context, 0,
                     {StringView(projectOption), "--format=D3D12_SM6", "--define=SCALE=2",
                      "--source-layout=compact", compute}));
    CHECK(Contains(captured.out, " hit Success"));
    CHECK(RunCommand(captured, context, 0,
                     {StringView(projectOption), "--format=D3D12_SM6", "--define=SCALE=2",
                      "--source-layout=lines", compute}));
    CHECK(Contains(captured.out, " miss Success"));
    char workRoot[ManagerPathBytes];
    bool exists = false;
    REQUIRE(test.fixture.Child("Project/Intermediate/ShaderWorkers", workRoot, sizeof(workRoot)));
    REQUIRE(platform::PhysicalFileSystem().DirectoryExists(workRoot, strlen(workRoot), exists));
    CHECK(exists);

    // job 실패는 1이고 진단은 표준 오류다(캐시 없이).
    CHECK(RunCommand(captured, context, 1,
                     {StringView(projectOption), "--format=D3D12_SM6", "--no-cache",
                      "--define=SCALE=2", "/Project/Test.rsf:NoSuchEntry:compute"}));
    CHECK(Contains(captured.out, " miss CompileError"));
    CHECK(Contains(captured.error, "shader-compile: D3D12_SM6 /Project/Test.rsf:NoSuchEntry"));
    CHECK(RunCommand(captured, context, 1,
                     {StringView(projectOption), "--format=NO_SUCH_FORMAT", compute}));
    CHECK(
        RunCommand(captured, context, 2,
                   {StringView(projectOption), "--format=D3D12_SM6", "--option=bogus=1", compute}));
}

namespace {

// 라이브러리 쿠킹 시험 원문이다(SCALE이 없는 퍼뮤테이션도 컴파일되게 기본값을 둔다).
constexpr char CookSource[] =
    "#ifndef SCALE\n"
    "#define SCALE 1\n"
    "#endif\n"
    "RWStructuredBuffer<uint> Output;\n"
    "[numthreads(4, 1, 1)]\n"
    "void CSMain(uint3 id : SV_DispatchThreadID) { Output[id.x] = id.x * SCALE; }\n"
    "float4 PSMain() : SV_Target { return float4(1.0, 0.0, 0.0, 1.0); }\n";
constexpr char CookEntry[] = "/Project/Cook.rsf";

// 라이브러리 쿠킹 시험 타입이다(CookEngine 밖은 Project 소속 — /Project/Cook.rsf).
ROCKS_SHADER_TYPE_NAME(CookComputeName, "CookCompute");
ROCKS_SHADER_TYPE_NAME(CookPixelName, "CookPixel");
ROCKS_SHADER_TYPE_NAME(CookWaveName, "CookWave");
ROCKS_SHADER_TYPE_NAME(CookEngineName, "CookEngine");
ROCKS_SHADER_TYPE_NAME(CookBrokenName, "CookBroken");
ROCKS_SHADER_TYPE_NAME(VertexInputAName, "CookVertexA");
ROCKS_SHADER_TYPE_NAME(VertexInputBName, "CookVertexB");

constexpr ShaderPermutationDimension CookScale[] = {
    ShaderPermutationDimension::IntRange("SCALE", 1, 3)};
constexpr ShaderPermutationDimension CookSingleScale[] = {
    ShaderPermutationDimension::IntRange("SCALE", 1, 1)};
constexpr ShaderPermutationDimension CookDebug[] = {
    ShaderPermutationDimension::Bool("USE_DEBUG", true)};
constexpr ShaderParameterMember CookPassMembers[] = {{"tint", ShaderParameterType::Float4, 0, 0}};
constexpr ShaderParameterLayout CookPixelLayouts[] = {
    {"PassConstants", false, 16, CookPassMembers}};

// Vulkan에서 SCALE = 3(퍼뮤테이션 2)을 뺀다.
bool CookComputeFilter(VertexInputTypeId, uint32 permutationId,
                       const ShaderFormatFacts& format) noexcept {
    return format.backend != ShaderBackend::Vulkan || permutationId != 2;
}

// 정점 입력 B는 Vulkan에서 뺀다.
bool CookVertexBFilter(const ShaderTypeDesc&, uint32, const ShaderFormatFacts& format) noexcept {
    return format.backend != ShaderBackend::Vulkan;
}

constexpr ShaderTypeDesc MakeCookCompute() noexcept {
    ShaderTypeDesc desc = MakeShaderTypeDesc(CookComputeName, CookEntry, "CSMain",
                                             ShaderStageCompute, ShaderTypeOwner::Project);
    desc.requiredFeatures = ShaderFeatureCompute;
    desc.permutation = ShaderPermutationDomain{CookScale};
    desc.shouldCompile = &CookComputeFilter;
    return desc;
}

constexpr ShaderTypeDesc MakeCookPixel() noexcept {
    ShaderTypeDesc desc = MakeShaderTypeDesc(CookPixelName, CookEntry, "PSMain", ShaderStagePixel,
                                             ShaderTypeOwner::Project);
    desc.requiredFeatures = ShaderFeatureVertexViewportLayerOutput;
    desc.flags = ShaderTypeVertexInputAxis;
    desc.permutation = ShaderPermutationDomain{CookDebug};
    desc.parameterLayouts = CookPixelLayouts;
    return desc;
}

constexpr ShaderTypeDesc MakeCookWave() noexcept {
    ShaderTypeDesc desc = MakeShaderTypeDesc(CookWaveName, CookEntry, "CSMain", ShaderStageCompute,
                                             ShaderTypeOwner::Project);
    desc.requiredFeatures = ShaderFeatureCompute | ShaderFeatureWaveOperations;
    desc.permutation = ShaderPermutationDomain{CookSingleScale};
    return desc;
}

constexpr ShaderTypeDesc MakeCookBroken() noexcept {
    ShaderTypeDesc desc = MakeShaderTypeDesc(CookBrokenName, CookEntry, "NoSuchEntry",
                                             ShaderStageCompute, ShaderTypeOwner::Project);
    desc.permutation = ShaderPermutationDomain{CookSingleScale};
    return desc;
}

constexpr ShaderTypeDesc CookCompute = MakeCookCompute();
constexpr ShaderTypeDesc CookPixel = MakeCookPixel();
constexpr ShaderTypeDesc CookWave = MakeCookWave();
constexpr ShaderTypeDesc CookBroken = MakeCookBroken();
// Engine 소속은 Project 라이브러리에 들지 않는다(원문이 없어도 열거되지 않으므로 컴파일하지
// 않는다).
constexpr ShaderTypeDesc CookEngine =
    MakeShaderTypeDesc(CookEngineName, "/Engine/Private/NotCooked.rsf", "Main", ShaderStagePixel,
                       ShaderTypeOwner::Engine);

// 정점 입력 타입이다(등록부가 id 순으로 정렬한다 — 등록 순서와 무관, RenderBase 10.6절 1항).
constexpr ShaderVertexInputType CookVertexInputs[] = {
    MakeMaterialVertexInputType(VertexInputBName, "/Project/CookVertexB.rsh",
                                ShaderTypeOwner::Project, &CookVertexBFilter),
    MakeMaterialVertexInputType(VertexInputAName, "/Project/CookVertexA.rsh",
                                ShaderTypeOwner::Project)};

// 쿠킹 결과 파일을 연다.
bool OpenCooked(const ShaderLibraryCookFormat& line, Array<uint8>& bytes,
                ShaderLibraryView& view) noexcept {
    bool existed = false;
    SHADER_MANAGER_TEST_REQUIRE(ReadWholeFile(platform::PhysicalFileSystem(), line.path.View(),
                                              NumericLimits<uint32>::Max(), bytes, existed));
    SHADER_MANAGER_TEST_REQUIRE(existed);
    const ShaderReadStatus opened = view.Open(bytes.View());
    SHADER_MANAGER_TEST_REQUIRE(opened);
    return true;
}

// 파일을 bytes로 덮어쓴다(손상 흉내).
bool OverwriteFile(const String& path, const Array<uint8>& bytes) noexcept {
    platform::File file;
    SHADER_MANAGER_TEST_REQUIRE(file.Open(path.CStr(), platform::FileOpenMode::CreateAlways));
    SHADER_MANAGER_TEST_REQUIRE(file.WriteAll(bytes.Data(), bytes.Size()).status);
    SHADER_MANAGER_TEST_REQUIRE(file.Close());
    return true;
}

bool HasEntry(const ShaderLibraryView& view, const ShaderTypeName& type,
              VertexInputTypeId vertexInput, uint32 permutation, ShaderLibraryEntry& out) noexcept {
    return view.Find(ShaderLibraryKey{0, type.hash, vertexInput, permutation}, out);
}

} // namespace

TEST(ShaderLibraryCook_CooksFiltersAndPublishes) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("librarycook", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderLibraryCook_CooksFiltersAndPublishes: %s\n", skip);
        }

        return;
    }

    REQUIRE(test.fixture.Write("Project/Shaders/Cook.rsf", CookSource));

    ShaderTypeRegistry registry(TestAllocator());
    const ShaderTypeDesc* const types[] = {&CookCompute, &CookPixel, &CookWave, &CookEngine};
    REQUIRE(registry.Register(types));
    // 정점 입력 id가 이름 해시가 아니면 등록부가 거부한다(목록 전체).
    const ShaderVertexInputType badInputs[] = {
        CookVertexInputs[0],
        {1, VertexInputAName.name, "/Project/CookVertexA.rsh", ShaderTypeOwner::Project, nullptr}};
    CHECK(registry.RegisterVertexInputTypes(badInputs).Error() == ErrorCode::InvalidArgument);
    CHECK(registry.VertexInputTypes().IsEmpty());
    REQUIRE(registry.RegisterVertexInputTypes(CookVertexInputs));
    // 두 번째 쿠킹이 너겟에 적중하게 캐시를 둔다.
    REQUIRE(test.fixture.Write("Project/Config/AssetNuggets.json5", NuggetSettings));
    char project[ManagerPathBytes];
    REQUIRE(test.fixture.Child("Project", project, sizeof(project)));
    NuggetSystemClock clock;
    NuggetCache cache(TestAllocator(), platform::PhysicalFileSystem(), clock);
    REQUIRE(OpenShaderNuggetCache(cache, TestAllocator(), platform::PhysicalFileSystem(),
                                  StringView(project), nullptr));
    ShaderCompileManagerConfig config = test.Config("CookWork");
    config.cache = &cache;
    ShaderCompileManager manager(config);
    REQUIRE(manager.Start());
    char output[ManagerPathBytes];
    REQUIRE(test.fixture.Child("Cooked/Shaders", output, sizeof(output)));
    const ShaderFormatSnapshot* const formats[] = {&test.d3d12, &test.vulkan};
    ShaderLibraryCookDesc desc;
    desc.allocator = &TestAllocator();
    desc.registry = &registry;
    desc.formats = formats;
    desc.library = ShaderLibraryKind::Project;
    desc.manager = &manager;
    desc.outputDirectory = StringView(output);
    ShaderLibraryCookReport report(TestAllocator());
    // Freeze 전에는 NotReady다.
    const Result<void> early = CookShaderLibraries(desc, report);
    CHECK(!early && early.Error() == ErrorCode::NotReady);
    REQUIRE(registry.Freeze());
    // Freeze 뒤 정점 입력 타입 등록은 닫혔다.
    CHECK(registry.RegisterVertexInputTypes(CookVertexInputs).Error() == ErrorCode::ScopeClosed);

    // 문턱 0이면 새로 컴파일한 job마다 이름 한 줄을 남긴다(SSD111).
    SlowShaderLogCapture slow;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    LogSystem logs(TestAllocator(), logConfig);
    REQUIRE(logs.Start());
    REQUIRE(logs.AddSink(slow));
    LogInstallScope installed(logs);
    desc.slowJobMilliseconds = 0;
    const Result<void> cooked = CookShaderLibraries(desc, report);
    for (const ShaderLibraryCookJobFailure& failure : report.failures) {
        fprintf(stderr, "cook job %s %s %u: %s\n", failure.formatId, failure.typeName,
                failure.permutationId, failure.diagnostics.Data());
    }

    REQUIRE(cooked);
    REQUIRE(report.formats.Size() == 2);
    const ShaderLibraryCookFormat& d3d12 = report.formats[0];
    const ShaderLibraryCookFormat& vulkan = report.formats[1];
    CHECK(StringView(d3d12.formatId) == "D3D12_SM6" && StringView(vulkan.formatId) == "VULKAN_SM5");
    CHECK(d3d12.outcome == ShaderLibraryCookOutcome::Written &&
          vulkan.outcome == ShaderLibraryCookOutcome::Written);
    // D3D12: Compute 3 + Pixel 2(정점 입력 A·B, 개발 전용 퍼뮤테이션 제외) + Wave 1. Vulkan:
    // Compute 2 (거르기) + Pixel 1(정점 입력 B 거르기), Wave는 기능이 없어 빠진다.
    CHECK(d3d12.jobs == 6 && d3d12.entries == 6 && d3d12.failedJobs == 0);
    CHECK(vulkan.jobs == 3 && vulkan.entries == 3);
    (void)logs.Pump();
    CHECK(slow.count == d3d12.jobs + vulkan.jobs - d3d12.cacheHits - vulkan.cacheHits);
    // Compute의 퍼뮤테이션 D3D12 셋과 Vulkan 둘이다(이름은 타입 이름이다).
    CHECK(slow.named == 5);
    // 같은 원문·정의는 같은 코드다: Wave = Compute SCALE 1, Pixel A = Pixel B.
    CHECK(d3d12.codes == 4 && vulkan.codes == 3);

    char hex[ContentHash::HexBytes + 1];
    d3d12.fileHash.ToHex(hex);
    char expectedName[ManagerPathBytes];
    snprintf(expectedName, sizeof(expectedName), "%s/Project-D3D12_SM6-%.16s.rshl", output, hex);
    CHECK(d3d12.path.View() == StringView(expectedName));

    Array<uint8> bytes(TestAllocator());
    ShaderLibraryView view;
    REQUIRE(OpenCooked(d3d12, bytes, view));
    CHECK(view.Kind() == ShaderLibraryKind::Project && view.FileHash() == d3d12.fileHash);
    CHECK(view.Facts().FormatId() == StringView("D3D12_SM6") &&
          view.Facts().backend == ShaderBackend::D3D12 &&
          view.Facts().features == test.d3d12.definition.features);
    CHECK(view.FormatDefinitionHash() == test.d3d12.definition.hash);
    CHECK(view.TypeSetHash() == registry.TypeSetDigest());
    ShaderLibraryEntry entry;
    for (uint32 permutation = 0; permutation < 3; ++permutation) {
        CHECK(HasEntry(view, CookComputeName, NoVertexInputType, permutation, entry));
        CHECK(entry.stage == ShaderStageCompute && !entry.developmentOnly &&
              entry.layoutSignature == ContentHash{} && entry.runtimeFeatures == 0);
        CHECK(!view.Value(entry, ShaderLibraryValueCode).IsEmpty());
    }

    ShaderLibraryEntry wave;
    ShaderLibraryEntry computeOne;
    REQUIRE(HasEntry(view, CookWaveName, NoVertexInputType, 0, wave));
    REQUIRE(HasEntry(view, CookComputeName, NoVertexInputType, 0, computeOne));
    CHECK(wave.codeIndex == computeOne.codeIndex);
    ShaderLibraryEntry pixelA;
    ShaderLibraryEntry pixelB;
    REQUIRE(HasEntry(view, CookPixelName, VertexInputAName.hash, 0, pixelA));
    REQUIRE(HasEntry(view, CookPixelName, VertexInputBName.hash, 0, pixelB));
    CHECK(pixelA.codeIndex == pixelB.codeIndex);
    CHECK(pixelA.runtimeFeatures == ShaderFeatureVertexViewportLayerOutput &&
          pixelA.layoutSignature == ShaderParameterLayoutSignature(CookPixelLayouts));
    CHECK(!HasEntry(view, CookPixelName, VertexInputAName.hash, 1, entry));
    CHECK(!HasEntry(view, CookEngineName, NoVertexInputType, 0, entry));
    CHECK(view.TypeName(CookPixelName.hash) == StringView("CookPixel"));

    Array<uint8> vulkanBytes(TestAllocator());
    ShaderLibraryView vulkanView;
    REQUIRE(OpenCooked(vulkan, vulkanBytes, vulkanView));
    CHECK(vulkanView.Facts().backend == ShaderBackend::Vulkan);
    CHECK(!HasEntry(vulkanView, CookComputeName, NoVertexInputType, 2, entry));
    CHECK(!HasEntry(vulkanView, CookPixelName, VertexInputBName.hash, 0, entry));
    CHECK(!HasEntry(vulkanView, CookWaveName, NoVertexInputType, 0, entry));
    CHECK(HasEntry(vulkanView, CookPixelName, VertexInputAName.hash, 0, entry));

    // 다시 쿠킹하면 같은 byte라 그대로 둔다(너겟 적중).
    ShaderLibraryCookReport again(TestAllocator());
    REQUIRE(CookShaderLibraries(desc, again));
    REQUIRE(again.formats.Size() == 2);
    // 너겟 적중은 컴파일하지 않았으므로 문턱 0에서도 남기지 않는다.
    const uint32 compiledLines = slow.count;
    (void)logs.Pump();
    CHECK(again.formats[0].cacheHits == again.formats[0].jobs && slow.count == compiledLines);
    CHECK(again.formats[0].outcome == ShaderLibraryCookOutcome::Unchanged &&
          again.formats[1].outcome == ShaderLibraryCookOutcome::Unchanged);
    CHECK(again.formats[0].path.View() == d3d12.path.View() &&
          again.formats[0].fileHash == d3d12.fileHash);

    // 같은 이름의 다른 byte는 손대지 않고 CorruptEntry다.
    bytes[bytes.Size() - 1] ^= 0x01;
    REQUIRE(OverwriteFile(d3d12.path, bytes));
    ShaderLibraryCookReport corrupt(TestAllocator());
    const Result<void> collided = CookShaderLibraries(desc, corrupt);
    CHECK(!collided && collided.Error() == ErrorCode::AlreadyExists);
    REQUIRE(corrupt.formats.Size() == 2);
    CHECK(corrupt.formats[0].outcome == ShaderLibraryCookOutcome::CorruptEntry &&
          corrupt.formats[1].outcome == ShaderLibraryCookOutcome::Unchanged);
    Array<uint8> kept(TestAllocator());
    bool existed = false;
    REQUIRE(ReadWholeFile(platform::PhysicalFileSystem(), d3d12.path.View(), bytes.Size(), kept,
                          existed));
    CHECK(kept.Size() == bytes.Size() && memcmp(kept.Data(), bytes.Data(), bytes.Size()) == 0);

    // 개발 전용을 담으면 다른 파일이고 개발 전용 항목이 표시된다.
    desc.includeDevelopment = true;
    // 문턱이 높으면 새로 컴파일해도 남기지 않는다.
    desc.slowJobMilliseconds = NumericLimits<uint32>::Max();
    ShaderLibraryCookReport development(TestAllocator());
    REQUIRE(CookShaderLibraries(desc, development));
    CHECK(development.formats[0].outcome == ShaderLibraryCookOutcome::Written &&
          development.formats[0].entries == 8 && development.formats[1].entries == 4);
    (void)logs.Pump();
    CHECK(development.formats[0].cacheHits < development.formats[0].jobs &&
          slow.count == compiledLines);
    CHECK(!(development.formats[0].path.View() == d3d12.path.View()));
    Array<uint8> developmentBytes(TestAllocator());
    ShaderLibraryView developmentView;
    REQUIRE(OpenCooked(development.formats[0], developmentBytes, developmentView));
    REQUIRE(HasEntry(developmentView, CookPixelName, VertexInputAName.hash, 1, entry));
    CHECK(entry.developmentOnly);
    REQUIRE(HasEntry(developmentView, CookPixelName, VertexInputAName.hash, 0, entry));
    CHECK(!entry.developmentOnly);
    // 공급자 메모리 라이브러리(SSD16)는 같은 입력의 쿠킹 파일과 같은 byte다.
    const ShaderFormatSnapshot* const onlyD3d12[] = {&test.d3d12};
    ShaderLibraryCookDesc memoryDesc = desc;
    memoryDesc.formats = onlyD3d12;
    memoryDesc.outputDirectory = StringView();
    ShaderLibraryCookReport memoryReport(TestAllocator());
    Array<uint8> memory(TestAllocator());
    REQUIRE(CompileShaderLibrary(memoryDesc, memoryReport, memory));
    REQUIRE(memoryReport.formats.Size() == 1);
    CHECK(memoryReport.formats[0].outcome == ShaderLibraryCookOutcome::Built &&
          memoryReport.formats[0].path.IsEmpty());
    CHECK(memory.Size() == developmentBytes.Size() &&
          memcmp(memory.Data(), developmentBytes.Data(), memory.Size()) == 0);
    CHECK(!CompileShaderLibrary(desc, memoryReport, memory));
    manager.Shutdown();
    cache.Shutdown(0);
}

namespace {

// 생성 include 연결 시험 원문이다(RenderBase 10.6절 2항): 정점 입력 축 PS가 고정 가상 경로를
// include하고, 정점 입력 타입마다 다른 .rsh가 색을 정한다.
constexpr char VertexAxisSource[] = "#include \"/Engine/Generated/VertexInput.rsh\"\n"
                                    "float4 PSMain() : SV_Target { return VERTEX_INPUT_COLOR; }\n";
constexpr char VertexAxisInputA[] = "#pragma once\n"
                                    "#define VERTEX_INPUT_COLOR float4(1.0, 0.0, 0.0, 1.0)\n";
constexpr char VertexAxisInputB[] = "#pragma once\n"
                                    "#define VERTEX_INPUT_COLOR float4(0.0, 1.0, 0.0, 1.0)\n";

ROCKS_SHADER_TYPE_NAME(VertexAxisPixelName, "CookVertexAxisPixel");
ROCKS_SHADER_TYPE_NAME(VertexAxisFlatName, "CookVertexAxisFlat");

constexpr ShaderTypeDesc MakeVertexAxisPixel(ShaderTypeName name, uint32 flags) noexcept {
    ShaderTypeDesc desc = MakeShaderTypeDesc(name, "/Project/VertexAxis.rsf", "PSMain",
                                             ShaderStagePixel, ShaderTypeOwner::Project);
    desc.flags = flags;
    return desc;
}

constexpr ShaderTypeDesc VertexAxisPixel =
    MakeVertexAxisPixel(VertexAxisPixelName, ShaderTypeVertexInputAxis);
// 축이 없는 타입은 연결이 없어 그 include가 GeneratedSource 오류다.
constexpr ShaderTypeDesc VertexAxisFlat = MakeVertexAxisPixel(VertexAxisFlatName, 0);

constexpr ShaderVertexInputType VertexAxisInputs[] = {
    MakeMaterialVertexInputType(VertexInputAName, "/Project/CookVertexA.rsh",
                                ShaderTypeOwner::Project),
    MakeMaterialVertexInputType(VertexInputBName, "/Project/CookVertexB.rsh",
                                ShaderTypeOwner::Project)};

} // namespace

// 정점 입력 축 job은 /Engine/Generated/VertexInput.rsh를 그 정점 입력 타입 원문으로 잇는다: 같은
// 셰이더 타입·퍼뮤테이션이라도 정점 입력 타입마다 코드와 키가 다르다. 축 없는 타입의 같은 include는
// 전처리 오류(GeneratedSource)다.
TEST(ShaderLibraryCook_VertexInputIncludeSelectsTheTypeSource) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("librarycookvertexaxis", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderLibraryCook_VertexInputIncludeSelectsTheTypeSource: %s\n", skip);
        }

        return;
    }

    REQUIRE(test.fixture.Write("Project/Shaders/VertexAxis.rsf", VertexAxisSource));
    REQUIRE(test.fixture.Write("Project/Shaders/CookVertexA.rsh", VertexAxisInputA));
    REQUIRE(test.fixture.Write("Project/Shaders/CookVertexB.rsh", VertexAxisInputB));
    ShaderCompileManager manager(test.Config("CookVertexAxisWork"));
    REQUIRE(manager.Start());
    const ShaderFormatSnapshot* const formats[] = {&test.d3d12};
    ShaderLibraryCookDesc desc;
    desc.allocator = &TestAllocator();
    desc.formats = formats;
    desc.library = ShaderLibraryKind::Project;
    desc.manager = &manager;

    ShaderTypeRegistry registry(TestAllocator());
    const ShaderTypeDesc* const types[] = {&VertexAxisPixel};
    REQUIRE(registry.Register(types));
    REQUIRE(registry.RegisterVertexInputTypes(VertexAxisInputs));
    REQUIRE(registry.Freeze());
    desc.registry = &registry;
    ShaderLibraryCookReport report(TestAllocator());
    Array<uint8> bytes(TestAllocator());
    const Result<void> built = CompileShaderLibrary(desc, report, bytes);
    for (const ShaderLibraryCookJobFailure& failure : report.failures) {
        fprintf(stderr, "cook job %s: %s\n", failure.typeName, failure.diagnostics.Data());
    }

    REQUIRE(built);
    REQUIRE(report.formats.Size() == 1);
    CHECK(report.formats[0].jobs == 2 && report.formats[0].entries == 2 &&
          report.formats[0].codes == 2);
    ShaderLibraryView view;
    REQUIRE(view.Open(bytes.View()));
    ShaderLibraryEntry entryA;
    ShaderLibraryEntry entryB;
    REQUIRE(HasEntry(view, VertexAxisPixelName, VertexInputAName.hash, 0, entryA));
    REQUIRE(HasEntry(view, VertexAxisPixelName, VertexInputBName.hash, 0, entryB));
    CHECK(entryA.codeIndex != entryB.codeIndex);

    ShaderTypeRegistry flatRegistry(TestAllocator());
    const ShaderTypeDesc* const flatTypes[] = {&VertexAxisFlat};
    REQUIRE(flatRegistry.Register(flatTypes));
    REQUIRE(flatRegistry.RegisterVertexInputTypes(VertexAxisInputs));
    REQUIRE(flatRegistry.Freeze());
    desc.registry = &flatRegistry;
    ShaderLibraryCookReport flatReport(TestAllocator());
    CHECK(!CompileShaderLibrary(desc, flatReport, bytes));
    REQUIRE(flatReport.failures.Size() == 1);
    CHECK(flatReport.failures[0].status == ShaderCompileStatus::PreprocessError &&
          Contains(flatReport.failures[0].diagnostics, "GeneratedSource"));
    manager.Shutdown();
}

namespace {

// 머티리얼 pass 시험 원문이다(16.5절 SSD88): 생성 원문 include가 묶음의 materialSource로 이어진다.
constexpr char MaterialPassSource[] = "#include \"/Engine/Generated/Material.rsh\"\n"
                                      "float4 PSMain() : SV_Target { return MaterialColor(); }\n";
constexpr char MaterialRed[] = "float4 MaterialColor() { return float4(1.0, 0.0, 0.0, 1.0); }\n";
// 경고(벡터 암시적 잘림)가 있는 생성 원문이다 — 머티리얼 job은 경고를 오류로 다루지 않는다.
constexpr char MaterialGreen[] = "float4 MaterialColor() {\n"
                                 "    float2 rg = float4(0.0, 1.0, 0.0, 1.0);\n"
                                 "    return float4(rg, 0.0, 1.0);\n"
                                 "}\n";

ROCKS_SHADER_TYPE_NAME(MaterialPassName, "CookMaterialPass");
ROCKS_SHADER_TYPE_NAME(MaterialFullscreenName, "CookMaterialFullscreen");

constexpr ShaderPermutationDimension MaterialPassDimensions[] = {
    ShaderPermutationDimension::Bool("MATERIAL_TEST_SECOND")};

// 시험 traits 해석(실제 해석기는 RendererShaders): 첫 byte가 1이면 모든 퍼뮤테이션, 아니면 0만.
bool MaterialTraitsSelect(Span<const uint8> traits, VertexInputTypeId, uint32 permutationId,
                          const ShaderFormatFacts&) noexcept {
    return permutationId == 0 || (!traits.IsEmpty() && traits[0] == 1);
}

// 시험 traits의 둘째 byte가 1이면 퍼뮤테이션 1만 PS storage image를 쓴다(16.5절 SSD105).
uint32 MaterialTraitsStore(Span<const uint8> traits, VertexInputTypeId, uint32 permutationId,
                           const ShaderFormatFacts& format) noexcept {
    const bool stores = permutationId == 1 && traits.Size() > 1 && traits[1] == 1;
    return stores ? format.features & ShaderFeaturePixelStorage : 0u;
}

constexpr ShaderTypeDesc MakeMaterialPass() noexcept {
    ShaderTypeDesc desc = MakeShaderTypeDesc(MaterialPassName, "/Project/MaterialPass.rsf",
                                             "PSMain", ShaderStagePixel, ShaderTypeOwner::Project);
    desc.flags = ShaderTypeMaterialShader | ShaderTypeVertexInputAxis;
    desc.permutation = ShaderPermutationDomain{MaterialPassDimensions};
    desc.materialShouldCompile = &MaterialTraitsSelect;
    return desc;
}

// 퍼뮤테이션 1이 PS storage image에 쓰는 pass다.
constexpr char MaterialStorePassSource[] =
    "#include \"/Engine/Generated/Material.rsh\"\n"
    "#if MATERIAL_TEST_SECOND\n"
    "ROCKS_IMAGE_FORMAT(r32ui) RWTexture3D<uint> Marks;\n"
    "#endif\n"
    "float4 PSMain(float4 position : SV_Position) : SV_Target {\n"
    "#if MATERIAL_TEST_SECOND\n"
    "    Marks[uint3(uint2(position.xy), 0u)] = 1u;\n"
    "#endif\n"
    "    return MaterialColor();\n"
    "}\n";

ROCKS_SHADER_TYPE_NAME(MaterialStorePassName, "CookMaterialStorePass");

constexpr ShaderTypeDesc MakeMaterialStorePass(ShaderMaterialFeaturesFunction features) noexcept {
    ShaderTypeDesc desc =
        MakeShaderTypeDesc(MaterialStorePassName, "/Project/MaterialStorePass.rsf", "PSMain",
                           ShaderStagePixel, ShaderTypeOwner::Project);
    desc.flags = ShaderTypeMaterialShader;
    desc.permutation = ShaderPermutationDomain{MaterialPassDimensions};
    desc.materialFeatures = features;
    return desc;
}

constexpr ShaderTypeDesc MaterialStorePass = MakeMaterialStorePass(&MaterialTraitsStore);
constexpr ShaderTypeDesc MaterialStoreUndeclared = MakeMaterialStorePass(nullptr);

constexpr ShaderTypeDesc MakeMaterialFullscreen() noexcept {
    ShaderTypeDesc desc = MakeShaderTypeDesc(MaterialFullscreenName, "/Project/MaterialPass.rsf",
                                             "PSMain", ShaderStagePixel, ShaderTypeOwner::Project);
    desc.flags = ShaderTypeMaterialShader;
    return desc;
}

constexpr ShaderTypeDesc MaterialPass = MakeMaterialPass();
constexpr ShaderTypeDesc MaterialFullscreen = MakeMaterialFullscreen();

// fill로 채우고 앞 8 byte 뒤의 한 byte만 tail로 바꾼 셰이더 집합 id다(같은 fill = 같은 묶음 id).
ContentHash MaterialSetId(uint8 fill, uint8 tail = 0) noexcept {
    ContentHash digest;
    memset(digest.bytes, fill, sizeof(digest.bytes));
    digest.bytes[ContentHash::Bytes - 1] ^= tail;
    return digest;
}

// 시험 머티리얼 AssetId다.
AssetId MaterialAsset(uint64 low) noexcept {
    return AssetId{Guid{0, low}};
}

MaterialShaderBundle MakeBundle(StringView format, const ContentHash& set, const char* source,
                                Span<const uint8> traits, Span<const VertexInputTypeId> inputs,
                                uint64 asset) noexcept {
    MaterialShaderBundle bundle;
    bundle.formatId = format;
    bundle.shaderSetId = set;
    bundle.materialSource = StringView(source);
    bundle.traits = traits;
    bundle.vertexInputTypes = inputs;
    bundle.asset = MaterialAsset(asset);
    return bundle;
}

} // namespace

// 머티리얼 묶음의 Project 라이브러리(16.5절 SSD85·SSD88): 같은 셰이더 집합의 합침(정점 입력 합집합·
// 작은 asset), 묶음 id 키, traits 거르기, 축 없는 타입, 경고를 오류로 다루지 않는 머티리얼 job,
// 묶음 id만 다른 쿠킹의 cookKey 차이(job 키는 같음), Engine 라이브러리 거부, 정규화 문제 셋
// (Collision·Inconsistent·UnknownVertexInput — 결정적 순서).
TEST(ShaderLibraryCook_MaterialBundlesFillTheProjectLibrary) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("librarycookmaterial", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderLibraryCook_MaterialBundlesFillTheProjectLibrary: %s\n", skip);
        }

        return;
    }

    REQUIRE(test.fixture.Write("Project/Shaders/MaterialPass.rsf", MaterialPassSource));
    ShaderCompileManager manager(test.Config("CookMaterialWork"));
    REQUIRE(manager.Start());
    ShaderTypeRegistry registry(TestAllocator());
    const ShaderTypeDesc* const types[] = {&MaterialPass, &MaterialFullscreen};
    REQUIRE(registry.Register(types));
    REQUIRE(registry.RegisterVertexInputTypes(VertexAxisInputs));
    REQUIRE(registry.Freeze());

    const uint8 allPermutations[] = {1};
    const uint8 firstPermutation[] = {0};
    const VertexInputTypeId onlyA[] = {VertexInputAName.hash};
    const VertexInputTypeId bothReversed[] = {VertexInputBName.hash, VertexInputAName.hash};
    const ContentHash red = MaterialSetId(0x21);
    const ContentHash green = MaterialSetId(0x42);
    // 같은 집합 red를 두 머티리얼이 쓴다(asset 7이 작다), 다른 형식의 묶음은 무시된다.
    const MaterialShaderBundle bundles[] = {
        MakeBundle("D3D12_SM6", red, MaterialRed, allPermutations, onlyA, 9),
        MakeBundle("D3D12_SM6", green, MaterialGreen, firstPermutation, onlyA, 3),
        MakeBundle("D3D12_SM6", red, MaterialRed, allPermutations, bothReversed, 7),
        MakeBundle("VULKAN_SM5", red, MaterialRed, allPermutations, onlyA, 9)};
    const ShaderFormatSnapshot* const formats[] = {&test.d3d12};
    ShaderLibraryCookDesc desc;
    desc.allocator = &TestAllocator();
    desc.registry = &registry;
    desc.formats = formats;
    desc.library = ShaderLibraryKind::Project;
    desc.manager = &manager;
    desc.materialBundles = bundles;
    ShaderLibraryCookReport report(TestAllocator());
    Array<uint8> bytes(TestAllocator());
    const Result<void> built = CompileShaderLibrary(desc, report, bytes);
    for (const ShaderLibraryCookJobFailure& failure : report.failures) {
        fprintf(stderr, "material job %s: %s\n", failure.typeName, failure.diagnostics.Data());
    }

    REQUIRE(built);
    REQUIRE(report.formats.Size() == 1);
    const ShaderLibraryCookFormat& line = report.formats[0];
    // red: pass × {A, B} × 퍼뮤테이션 둘 + 전체 화면 하나 = 5, green: pass × {A} × 퍼뮤테이션 0 +
    // 전체 화면 하나 = 2.
    CHECK(line.materialBundles == 2u && line.jobs == 7u && line.entries == 7u);
    ShaderLibraryView view;
    REQUIRE(view.Open(bytes.View()));
    CHECK(view.Kind() == ShaderLibraryKind::Project);
    const uint64 redBundle = MaterialShaderBundleId(red);
    const uint64 greenBundle = MaterialShaderBundleId(green);
    ShaderLibraryEntry entry;
    for (const VertexInputTypeId input : {VertexInputAName.hash, VertexInputBName.hash}) {
        for (uint32 permutation = 0; permutation < 2; ++permutation) {
            CHECK(view.Find(ShaderLibraryKey{redBundle, MaterialPassName.hash, input, permutation},
                            entry));
        }
    }

    CHECK(view.Find(ShaderLibraryKey{redBundle, MaterialFullscreenName.hash, NoVertexInputType, 0},
                    entry));
    CHECK(view.Find(ShaderLibraryKey{greenBundle, MaterialPassName.hash, VertexInputAName.hash, 0},
                    entry));
    CHECK(!view.Find(ShaderLibraryKey{greenBundle, MaterialPassName.hash, VertexInputAName.hash, 1},
                     entry));
    CHECK(!view.Find(ShaderLibraryKey{greenBundle, MaterialPassName.hash, VertexInputBName.hash, 0},
                     entry));
    // 원문이 다르면 코드가 다르다.
    ShaderLibraryEntry redPass;
    ShaderLibraryEntry greenPass;
    REQUIRE(view.Find(ShaderLibraryKey{redBundle, MaterialPassName.hash, VertexInputAName.hash, 0},
                      redPass));
    REQUIRE(view.Find(
        ShaderLibraryKey{greenBundle, MaterialPassName.hash, VertexInputAName.hash, 0}, greenPass));
    CHECK(redPass.codeIndex != greenPass.codeIndex);

    // Engine 라이브러리는 머티리얼 묶음을 받지 않는다.
    ShaderLibraryCookDesc engineDesc = desc;
    engineDesc.library = ShaderLibraryKind::Engine;
    ShaderLibraryCookReport engineReport(TestAllocator());
    Array<uint8> engineBytes(TestAllocator());
    CHECK(CompileShaderLibrary(engineDesc, engineReport, engineBytes).Error() ==
          ErrorCode::InvalidArgument);

    // green의 집합 id만 바꾸면(원문 같음) 코드는 같고 묶음 id 열과 cookKey가 다르다.
    const ContentHash greenRenamed = MaterialSetId(0x43);
    const MaterialShaderBundle renamed[] = {
        bundles[0],
        MakeBundle("D3D12_SM6", greenRenamed, MaterialGreen, firstPermutation, onlyA, 3),
        bundles[2]};
    desc.materialBundles = renamed;
    ShaderLibraryCookReport renamedReport(TestAllocator());
    Array<uint8> renamedBytes(TestAllocator());
    REQUIRE(CompileShaderLibrary(desc, renamedReport, renamedBytes));
    REQUIRE(renamedReport.formats.Size() == 1);
    CHECK(renamedReport.formats[0].jobs == line.jobs &&
          renamedReport.formats[0].codes == line.codes);
    CHECK(!(renamedReport.formats[0].cookKey == line.cookKey));
    CHECK(!(renamedBytes.Size() == bytes.Size() &&
            memcmp(renamedBytes.Data(), bytes.Data(), bytes.Size()) == 0));

    // 정규화 문제: 앞 8 byte가 같은 두 집합(Collision), 같은 집합의 다른 원문(Inconsistent),
    // 등록되지 않은 정점 입력 타입(UnknownVertexInput). 정렬 순으로 남고 그 형식은 만들지 않는다.
    const ContentHash redTwin = MaterialSetId(0x21, 0x01);
    const VertexInputTypeId unknownInput[] = {ShaderTypeNameHash("NoSuchVertexInput")};
    const MaterialShaderBundle broken[] = {
        MakeBundle("D3D12_SM6", redTwin, MaterialRed, allPermutations, onlyA, 5),
        MakeBundle("D3D12_SM6", red, MaterialRed, allPermutations, onlyA, 9),
        MakeBundle("D3D12_SM6", green, MaterialRed, firstPermutation, onlyA, 4),
        MakeBundle("D3D12_SM6", green, MaterialGreen, firstPermutation, unknownInput, 3)};
    desc.materialBundles = broken;
    ShaderLibraryCookReport problems(TestAllocator());
    Array<uint8> none(TestAllocator());
    const Result<void> refused = CompileShaderLibrary(desc, problems, none);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument && none.IsEmpty());
    REQUIRE(problems.formats.Size() == 1);
    CHECK(problems.formats[0].outcome == ShaderLibraryCookOutcome::BundleFailed &&
          problems.formats[0].jobs == 0);
    REQUIRE(problems.bundleProblems.Size() == 3);
    // 같은 묶음 id 안에서는 SHA 순이다: redTwin(마지막 byte 0x20)이 red(0x21)보다 앞이다.
    const ShaderLibraryBundleProblem& collision = problems.bundleProblems[0];
    CHECK(collision.kind == ShaderLibraryBundleProblemKind::Collision &&
          collision.bundleId == redBundle && collision.shaderSetId == redTwin &&
          collision.asset == MaterialAsset(5) && collision.otherShaderSetId == red &&
          collision.otherAsset == MaterialAsset(9) &&
          StringView(collision.formatId) == "D3D12_SM6");
    // green은 asset 3(green 원문, 모르는 정점 입력)이 먼저이고 asset 4(red 원문)가 Inconsistent다.
    CHECK(problems.bundleProblems[1].kind == ShaderLibraryBundleProblemKind::UnknownVertexInput &&
          problems.bundleProblems[1].vertexInputType == unknownInput[0] &&
          problems.bundleProblems[1].asset == MaterialAsset(3));
    CHECK(problems.bundleProblems[2].kind == ShaderLibraryBundleProblemKind::Inconsistent &&
          problems.bundleProblems[2].asset == MaterialAsset(4));
    CHECK(StringView(ShaderLibraryBundleProblemKindName(
              ShaderLibraryBundleProblemKind::Collision)) == "Collision");
    manager.Shutdown();
}

// 머티리얼에 따라 더 요구하는 기능(16.5절 SSD105)이 컴파일 job과 라이브러리 항목에 함께 간다:
// 요구한 조합만 PS storage image를 쓸 수 있고, 그 항목만 런타임 확인 기능을 갖는다. 요구하지 않은
// 타입의 같은 셰이더는 컴파일되지 않는다.
TEST(ShaderLibraryCook_MaterialFeaturesReachTheJobAndTheEntry) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("librarycookfeatures", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderLibraryCook_MaterialFeaturesReachTheJobAndTheEntry: %s\n", skip);
        }

        return;
    }

    REQUIRE(test.fixture.Write("Project/Shaders/MaterialStorePass.rsf", MaterialStorePassSource));
    ShaderCompileManager manager(test.Config("CookFeaturesWork"));
    REQUIRE(manager.Start());
    const uint8 stores[] = {1, 1};
    const ContentHash set = MaterialSetId(0x51);
    const MaterialShaderBundle bundles[] = {
        MakeBundle("D3D12_SM6", set, MaterialRed, stores, {}, 3)};
    const ShaderFormatSnapshot* const formats[] = {&test.d3d12};
    ShaderLibraryCookDesc desc;
    desc.allocator = &TestAllocator();
    desc.formats = formats;
    desc.library = ShaderLibraryKind::Project;
    desc.manager = &manager;
    desc.materialBundles = bundles;

    ShaderTypeRegistry registry(TestAllocator());
    const ShaderTypeDesc* const types[] = {&MaterialStorePass};
    REQUIRE(registry.Register(types));
    REQUIRE(registry.Freeze());
    desc.registry = &registry;
    ShaderLibraryCookReport report(TestAllocator());
    Array<uint8> bytes(TestAllocator());
    const Result<void> built = CompileShaderLibrary(desc, report, bytes);
    for (const ShaderLibraryCookJobFailure& failure : report.failures) {
        fprintf(stderr, "feature job %s: %s\n", failure.typeName, failure.diagnostics.Data());
    }

    REQUIRE(built);
    ShaderLibraryView view;
    REQUIRE(view.Open(bytes.View()));
    const uint64 bundle = MaterialShaderBundleId(set);
    ShaderLibraryEntry plain;
    ShaderLibraryEntry storing;
    REQUIRE(view.Find(ShaderLibraryKey{bundle, MaterialStorePassName.hash, NoVertexInputType, 0},
                      plain));
    REQUIRE(view.Find(ShaderLibraryKey{bundle, MaterialStorePassName.hash, NoVertexInputType, 1},
                      storing));
    CHECK(plain.runtimeFeatures == 0);
    CHECK(storing.runtimeFeatures == ShaderFeaturePixelStorage);

    ShaderTypeRegistry undeclaredRegistry(TestAllocator());
    const ShaderTypeDesc* const undeclaredTypes[] = {&MaterialStoreUndeclared};
    REQUIRE(undeclaredRegistry.Register(undeclaredTypes));
    REQUIRE(undeclaredRegistry.Freeze());
    desc.registry = &undeclaredRegistry;
    ShaderLibraryCookReport refused(TestAllocator());
    CHECK(!CompileShaderLibrary(desc, refused, bytes));
    REQUIRE(refused.failures.Size() == 1);
    CHECK(refused.failures[0].permutationId == 1 &&
          Contains(refused.failures[0].diagnostics, "pixelStorage"));
    manager.Shutdown();
}

TEST(ShaderLibraryCook_JobFailuresKeepTheFormatUnwritten) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("librarycookfail", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderLibraryCook_JobFailuresKeepTheFormatUnwritten: %s\n", skip);
        }

        return;
    }

    REQUIRE(test.fixture.Write("Project/Shaders/Cook.rsf", CookSource));

    ShaderTypeRegistry registry(TestAllocator());
    const ShaderTypeDesc* const types[] = {&CookCompute, &CookBroken};
    REQUIRE(registry.Register(types));
    REQUIRE(registry.Freeze());
    ShaderCompileManager manager(test.Config("CookFailWork"));
    REQUIRE(manager.Start());
    char output[ManagerPathBytes];
    REQUIRE(test.fixture.Child("Cooked/Shaders", output, sizeof(output)));
    const ShaderFormatSnapshot* const formats[] = {&test.d3d12};
    ShaderLibraryCookDesc desc;
    desc.allocator = &TestAllocator();
    desc.registry = &registry;
    desc.formats = formats;
    desc.library = ShaderLibraryKind::Project;
    desc.manager = &manager;
    desc.outputDirectory = StringView(output);
    ShaderLibraryCookReport report(TestAllocator());
    const Result<void> cooked = CookShaderLibraries(desc, report);
    CHECK(!cooked && cooked.Error() == ErrorCode::DependencyFailed);
    REQUIRE(report.formats.Size() == 1);
    CHECK(report.formats[0].outcome == ShaderLibraryCookOutcome::JobsFailed &&
          report.formats[0].jobs == 4 && report.formats[0].failedJobs == 1 &&
          report.formats[0].path.IsEmpty());
    REQUIRE(report.failures.Size() == 1);
    CHECK(StringView(report.failures[0].typeName) == "CookBroken" &&
          StringView(report.failures[0].formatId) == "D3D12_SM6" &&
          report.failures[0].status == ShaderCompileStatus::CompileError &&
          !report.failures[0].diagnostics.IsEmpty());
    // 출력 디렉터리를 만들지도 않았다.
    bool exists = true;
    REQUIRE(platform::PhysicalFileSystem().DirectoryExists(output, strlen(output), exists));
    CHECK(!exists);
    CHECK(StringView(ShaderLibraryCookOutcomeName(ShaderLibraryCookOutcome::CorruptEntry)) ==
          "CorruptEntry");
    manager.Shutdown();
}

} // namespace shader_compile_manager_tests_file
