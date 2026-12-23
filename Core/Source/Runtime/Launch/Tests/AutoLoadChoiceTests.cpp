#include <Launch/Private/AutoLoadChoice.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <Projects/AutoLoadProject.h>
#include <TestSupport/Test.h>

// 자동 로드 결정 시험이다(Docs/Design/RocksStrata 43장 STD263): 건너뛰기 인자, 파일 없음·빈 파일,
// 틀린 파일, 지난 실패 표지, 없는·깨진 기술자, 정상 로드가 표지를 쓰는 것.
namespace auto_load_choice_tests_file {

using namespace rocks;
using launch::detail::AutoLoadChoice;
using launch::detail::ChooseAutoLoadProject;

namespace {

constexpr StringView ValidDescriptor = R"({ "fileVersion": 1, "engineVersion": "0.1" })";
// AutoLoadChoice.cpp의 로그 카테고리 이름이다.
constexpr StringView AutoLoadLogCategory = "Launch";
constexpr StringView SkipArguments[] = {"--self-test", "--run="};

// 시험 폴더(현재 폴더 아래 고유 이름 — 끝나면 지운다)다.
struct ChoiceFolder {
    ChoiceFolder() noexcept : root(allocator), file(allocator), descriptor(allocator) {
        StringBuilder<> name(allocator);
        REQUIRE(name.TryAppendFormat("rocks-auto-load-{}-{}", platform::CurrentProcessId(),
                                     platform::MonotonicTicks()));
        REQUIRE(root.TryAssign(name.View()));
        REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                            root.View().ByteCount()));
        REQUIRE(file.TryAssign(root.View()));
        REQUIRE(file.TryAppend("/AutoLoadProject.txt"));
        REQUIRE(descriptor.TryAssign(root.View()));
        REQUIRE(descriptor.TryAppend("/Scene.rocksproject"));
    }

    ~ChoiceFolder() noexcept {
        CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                            root.View().ByteCount()));
    }

    void Write(StringView path, StringView text) const noexcept {
        platform::File out;
        REQUIRE(out.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                         platform::FileOpenMode::CreateAlways));
        REQUIRE(out.WriteAll(text.Data(), text.ByteCount()).status);
        REQUIRE(out.Close());
    }

    bool IsMarked() const noexcept {
        auto marked = HasAutoLoadInProgress(file.View());
        CHECK(marked);
        return marked && marked.Value();
    }

    SystemAllocator allocator;
    String root;
    String file;
    String descriptor;
};

// 자동 로드가 남긴 Warning 수를 센다. 로그 시스템 자신의 Warning(설치 전에 버린 기록 수)은 앞서
// 돈 시험에 따라 달라지므로 카테고리로 가린다.
class WarningCountSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const bool counted =
            event.level == LogLevel::Warning && event.category == AutoLoadLogCategory;
        warnings += counted ? 1u : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

// 시험 하나 동안 설치하는 Manual LogSystem이다.
struct WarningCapture {
    WarningCapture() noexcept : logs(allocator, MakeConfig()) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    bool Start() noexcept {
        return logs.AddSink(sink).IsOk() && logs.Start().IsOk();
    }

    // 지금까지 남은 Warning 수다.
    uint32 Count() noexcept {
        logs.Pump();
        return sink.warnings;
    }

    SystemAllocator allocator;
    WarningCountSink sink;
    LogSystem logs;
};

} // namespace

TEST(AutoLoadChoice_LoadsTheProjectAndWritesTheMarker) {
    ChoiceFolder folder;
    folder.Write(folder.descriptor.View(), ValidDescriptor);
    REQUIRE(WriteAutoLoadProject(folder.file.View(), folder.descriptor.View()));
    String project(folder.allocator);
    const StringView arguments[] = {"--d3d12"};
    CHECK(ChooseAutoLoadProject(folder.file.View(), arguments, SkipArguments, project) ==
          AutoLoadChoice::Load);
    CHECK(project.View() == folder.descriptor.View());
    CHECK(folder.IsMarked());

    // 표지가 남은 채 다시 시작하면 건너뛴다. 표지를 지우는 것은 앱 몫이다.
    CHECK(ChooseAutoLoadProject(folder.file.View(), arguments, SkipArguments, project) ==
          AutoLoadChoice::PreviousFailure);
    CHECK(project.IsEmpty());
    CHECK(folder.IsMarked());
    REQUIRE(RemoveAutoLoadInProgress(folder.file.View()));
    CHECK(ChooseAutoLoadProject(folder.file.View(), arguments, SkipArguments, project) ==
          AutoLoadChoice::Load);
}

TEST(AutoLoadChoice_SkipArgumentsWin) {
    ChoiceFolder folder;
    folder.Write(folder.descriptor.View(), ValidDescriptor);
    REQUIRE(WriteAutoLoadProject(folder.file.View(), folder.descriptor.View()));
    String project(folder.allocator);
    const StringView exact[] = {"--d3d12", "--self-test"};
    CHECK(ChooseAutoLoadProject(folder.file.View(), exact, SkipArguments, project) ==
          AutoLoadChoice::Skipped);
    // '='로 끝나는 건너뛰기 인자는 값이 무엇이든 맞는다.
    const StringView command[] = {"--run=text-sync"};
    CHECK(ChooseAutoLoadProject(folder.file.View(), command, SkipArguments, project) ==
          AutoLoadChoice::Skipped);
    CHECK(project.IsEmpty());
    CHECK(!folder.IsMarked());
    // 그 밖의 것은 온 글자가 같아야 한다.
    const StringView similar[] = {"--self-test-type=Actor"};
    CHECK(ChooseAutoLoadProject(folder.file.View(), similar, SkipArguments, project) ==
          AutoLoadChoice::Load);
}

TEST(AutoLoadChoice_MissingAndEmptyFilesOpenNothing) {
    ChoiceFolder folder;
    String project(folder.allocator);
    CHECK(ChooseAutoLoadProject(folder.file.View(), {}, SkipArguments, project) ==
          AutoLoadChoice::NoProject);
    REQUIRE(WriteAutoLoadProject(folder.file.View(), StringView()));
    CHECK(ChooseAutoLoadProject(folder.file.View(), {}, SkipArguments, project) ==
          AutoLoadChoice::NoProject);
    CHECK(!folder.IsMarked());
}

TEST(AutoLoadChoice_BrokenFilesAndProjectsOpenNothing) {
    ChoiceFolder folder;
    String project(folder.allocator);
    folder.Write(folder.file.View(), "one\ntwo");
    CHECK(ChooseAutoLoadProject(folder.file.View(), {}, SkipArguments, project) ==
          AutoLoadChoice::UnreadableFile);

    // 없는 기술자와 깨진 기술자다. 표지를 쓰지 않는다.
    REQUIRE(WriteAutoLoadProject(folder.file.View(), folder.descriptor.View()));
    CHECK(ChooseAutoLoadProject(folder.file.View(), {}, SkipArguments, project) ==
          AutoLoadChoice::UnreadableProject);
    folder.Write(folder.descriptor.View(), "{");
    CHECK(ChooseAutoLoadProject(folder.file.View(), {}, SkipArguments, project) ==
          AutoLoadChoice::UnreadableProject);
    CHECK(project.IsEmpty());
    CHECK(!folder.IsMarked());
}

// 사람이 알아야 하는 결과(틀린 파일·지난 실패·읽지 못한 기술자)만 Warning을 하나씩 남긴다.
TEST(AutoLoadChoice_WarnsOnlyAboutProblems) {
    ChoiceFolder folder;
    String project(folder.allocator);
    WarningCapture capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);

    (void)ChooseAutoLoadProject(folder.file.View(), {}, SkipArguments, project);
    CHECK(capture.Count() == 0);
    folder.Write(folder.file.View(), "one\ntwo");
    (void)ChooseAutoLoadProject(folder.file.View(), {}, SkipArguments, project);
    CHECK(capture.Count() == 1);
    REQUIRE(WriteAutoLoadProject(folder.file.View(), folder.descriptor.View()));
    (void)ChooseAutoLoadProject(folder.file.View(), {}, SkipArguments, project);
    CHECK(capture.Count() == 2);
    folder.Write(folder.descriptor.View(), ValidDescriptor);
    (void)ChooseAutoLoadProject(folder.file.View(), {}, SkipArguments, project);
    CHECK(capture.Count() == 2);
    // 방금 쓴 표지가 남아 있다.
    (void)ChooseAutoLoadProject(folder.file.View(), {}, SkipArguments, project);
    CHECK(capture.Count() == 3);
}

} // namespace auto_load_choice_tests_file
