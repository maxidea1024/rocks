#include <TestSupport/Test.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Atomics.h>
#include <Platform/File.h>
#include <Platform/Clock.h>
#include <ShaderCompiler/ShaderWorkerLocation.h>

#include <string.h>

using namespace rocks;
namespace shader_worker_location_tests_file {

namespace {

// 경로 버퍼 크기다.
constexpr usize PathBytes = 512;
// 워커 파일 이름이다(플랫폼마다 둘 중 하나를 찾는다 — 시험은 Windows 이름 하나를 둔다).
constexpr char WorkerFileName[] = "ShaderCompileWorker.exe";
// 2026년 무렵의 시각이다.
constexpr int64 FileTicksForTest = 739000ll * 24 * 60 * 60 * platform::FileTicksPerSecond;

// 시험마다 쓰는 임시 폴더다(현재 폴더 아래, 끝나면 지운다).
struct ScratchRoot {
    ScratchRoot() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-scw-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
    }

    ~ScratchRoot() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    char root[160]{};
    usize length = 0;
};

// root/relative 경로를 out에 만든다.
StringView Join(const ScratchRoot& scratch, StringView relative, char (&out)[PathBytes]) noexcept {
    FixedStringBuilder text{Span<char>(out)};
    (void)text.TryAppendFormat("{}/{}", StringView(scratch.root, scratch.length), relative);
    out[text.ByteCount()] = '\0';
    return text.View();
}

// root/relative 폴더를 만들고 그 안에 워커 파일을 둔다.
bool PlaceWorker(const ScratchRoot& scratch, StringView relativeDirectory) noexcept {
    char directory[PathBytes];
    const StringView path = Join(scratch, relativeDirectory, directory);
    if (!platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path.Data(),
                                     path.ByteCount())) {
        return false;
    }

    char file[PathBytes];
    FixedStringBuilder text{Span<char>(file)};
    if (!text.TryAppendFormat("{}/{}", path, StringView(WorkerFileName))) {
        return false;
    }

    file[text.ByteCount()] = '\0';
    platform::File worker;
    if (!worker.Open(file, platform::FileOpenMode::CreateAlways)) {
        return false;
    }

    return static_cast<bool>(worker.Close());
}

// root/relative 폴더(실행 파일 폴더)를 만들고 끝 구분자를 붙인 경로를 out에 둔다.
bool MakeExecutableDirectory(const ScratchRoot& scratch, StringView relative,
                             char (&out)[PathBytes]) noexcept {
    const StringView path = Join(scratch, relative, out);
    if (!platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path.Data(),
                                     path.ByteCount())) {
        return false;
    }

    const usize bytes = path.ByteCount();
    if (bytes + 2 > PathBytes) {
        return false;
    }

    out[bytes] = '/';
    out[bytes + 1] = '\0';
    return true;
}

// 워커 파일을 마지막으로 쓴 시각을 정한다.
bool SetWorkerTime(const ScratchRoot& scratch, StringView relative, int64 ticks) noexcept {
    char file[PathBytes];
    const StringView path = Join(scratch, relative, file);
    return static_cast<bool>(
        platform::PhysicalFileSystem().SetModifiedTime(path.Data(), path.ByteCount(), ticks));
}

bool EndsWith(const char* text, StringView suffix) noexcept {
    const usize bytes = strlen(text);
    return bytes >= suffix.ByteCount() &&
           StringView(text + bytes - suffix.ByteCount(), suffix.ByteCount()) == suffix;
}

} // namespace

TEST(ShaderWorkerLocationFindsWorkerNextToExecutable) {
    ScratchRoot scratch;
    char executable[PathBytes];
    REQUIRE(MakeExecutableDirectory(scratch, "dotnet-windows-game-debug/bin", executable));
    REQUIRE(PlaceWorker(scratch, "dotnet-windows-game-debug/bin"));
    char worker[PathBytes];
    REQUIRE(shader::FindShaderCompileWorkerFrom(executable, worker, sizeof(worker)));
    CHECK(EndsWith(worker, "dotnet-windows-game-debug/bin/ShaderCompileWorker.exe"));
}

TEST(ShaderWorkerLocationFindsDefaultOutputSibling) {
    ScratchRoot scratch;
    char executable[PathBytes];
    REQUIRE(MakeExecutableDirectory(scratch, "dotnet-windows-rocksstrata-debug/bin", executable));
    REQUIRE(PlaceWorker(scratch, "dotnet-windows-shadercompileworker-debug/bin"));
    char worker[PathBytes];
    REQUIRE(shader::FindShaderCompileWorkerFrom(executable, worker, sizeof(worker)));
    CHECK(EndsWith(worker, "dotnet-windows-shadercompileworker-debug/bin/ShaderCompileWorker.exe"));
}

TEST(ShaderWorkerLocationFindsCustomOutputSibling) {
    ScratchRoot scratch;
    char executable[PathBytes];
    REQUIRE(MakeExecutableDirectory(scratch, "ci-strata/bin", executable));
    REQUIRE(PlaceWorker(scratch, "ci-strata-shadercompileworker/bin"));
    char worker[PathBytes];
    REQUIRE(shader::FindShaderCompileWorkerFrom(executable, worker, sizeof(worker)));
    CHECK(EndsWith(worker, "ci-strata-shadercompileworker/bin/ShaderCompileWorker.exe"));
}

// 출력 폴더를 정한 빌드와 아닌 빌드의 워커가 모두 있으면 나중에 빌드한 것이다.
TEST(ShaderWorkerLocationPrefersTheNewerSibling) {
    ScratchRoot scratch;
    char executable[PathBytes];
    REQUIRE(MakeExecutableDirectory(scratch, "dotnet-windows-rocksstrata-debug/bin", executable));
    REQUIRE(PlaceWorker(scratch, "dotnet-windows-shadercompileworker-debug/bin"));
    REQUIRE(PlaceWorker(scratch, "dotnet-windows-rocksstrata-debug-shadercompileworker/bin"));
    constexpr StringView Shared =
        "dotnet-windows-shadercompileworker-debug/bin/ShaderCompileWorker.exe";
    constexpr StringView Own =
        "dotnet-windows-rocksstrata-debug-shadercompileworker/bin/ShaderCompileWorker.exe";
    constexpr int64 Older = FileTicksForTest;
    constexpr int64 Newer = Older + platform::FileTicksPerSecond * 60;
    char worker[PathBytes];
    REQUIRE(SetWorkerTime(scratch, Shared, Older) && SetWorkerTime(scratch, Own, Newer));
    REQUIRE(shader::FindShaderCompileWorkerFrom(executable, worker, sizeof(worker)));
    CHECK(EndsWith(worker, Own));
    REQUIRE(SetWorkerTime(scratch, Shared, Newer) && SetWorkerTime(scratch, Own, Older));
    REQUIRE(shader::FindShaderCompileWorkerFrom(executable, worker, sizeof(worker)));
    CHECK(EndsWith(worker, Shared));
    // 같으면 자기 출력의 것이다.
    REQUIRE(SetWorkerTime(scratch, Own, Newer));
    REQUIRE(shader::FindShaderCompileWorkerFrom(executable, worker, sizeof(worker)));
    CHECK(EndsWith(worker, Own));

    char tiny[8];
    CHECK(!shader::FindShaderCompileWorkerFrom(executable, tiny, sizeof(tiny)));
}

TEST(ShaderWorkerLocationReportsMissingWorkerAndBadInput) {
    ScratchRoot scratch;
    char executable[PathBytes];
    REQUIRE(MakeExecutableDirectory(scratch, "ci-strata/bin", executable));
    char worker[PathBytes];
    CHECK(!shader::FindShaderCompileWorkerFrom(executable, worker, sizeof(worker)));
    // 다른 출력의 워커는 찾지 않는다.
    REQUIRE(PlaceWorker(scratch, "ci-other-shadercompileworker/bin"));
    CHECK(!shader::FindShaderCompileWorkerFrom(executable, worker, sizeof(worker)));
    // 끝 구분자가 없거나 빈 값·null은 거부한다.
    char noSeparator[PathBytes];
    (void)Join(scratch, "ci-strata/bin", noSeparator);
    CHECK(!shader::FindShaderCompileWorkerFrom(noSeparator, worker, sizeof(worker)));
    CHECK(!shader::FindShaderCompileWorkerFrom("", worker, sizeof(worker)));
    CHECK(!shader::FindShaderCompileWorkerFrom(nullptr, worker, sizeof(worker)));
    CHECK(!shader::FindShaderCompileWorkerFrom(executable, nullptr, sizeof(worker)));
}

TEST(ShaderWorkerLocationRejectsTooSmallOutput) {
    ScratchRoot scratch;
    char executable[PathBytes];
    REQUIRE(MakeExecutableDirectory(scratch, "ci-strata/bin", executable));
    REQUIRE(PlaceWorker(scratch, "ci-strata-shadercompileworker/bin"));
    char tiny[8];
    CHECK(!shader::FindShaderCompileWorkerFrom(executable, tiny, sizeof(tiny)));
}

} // namespace shader_worker_location_tests_file
