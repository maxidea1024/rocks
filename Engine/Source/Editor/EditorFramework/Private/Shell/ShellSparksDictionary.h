#pragma once

#include "ShellTagSources.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/DirectoryWatch.h>

namespace rocks {
class ProjectLayout;
} // namespace rocks

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

namespace rocks::input {
class ActionNameDictionary;
class ActionNameDictionaryBuilder;
} // namespace rocks::input

namespace rocks::tags {
class TagDictionary;
} // namespace rocks::tags

namespace rocks::editor {

// 사전 파일 자리다(Docs/Design/RocksStrata 34장 STD171 — `<Intermediate>/Sparks`).
inline constexpr StringView SparksDictionaryDirectoryName = "Sparks";
inline constexpr StringView SparksDictionaryFileName = "Project.sparkdict.json";
// 원천 폴더 이름이다(Config 아래 — STD170).
inline constexpr StringView SparksTagSourceDirectoryName = ShellTagSourceDirectoryName;
inline constexpr StringView SparksActionSourceDirectoryName = "InputActions";
// 마지막 원천 바뀜 뒤 다시 쓰기까지 기다리는 시간(초)이다(STD173 — 저장 한 번이 여러 이벤트로
// 온다).
inline constexpr double SparksDictionaryRefreshDelaySeconds = 0.5;
// 표시가 잇달아 와도 첫 표시 뒤 이만큼 지나면 다시 쓴다(초 — 이벤트가 끊이지 않아도 사전이 멈추지
// 않게, STD173).
inline constexpr double SparksDictionaryRefreshMaxWaitSeconds = 2.0;
// 원천 읽기·파일 쓰기가 원천 오류 아닌 이유로 실패하면 지연 뒤 다시 해 보는 횟수다(STD174 — 파일을
// 다른 프로세스가 잠깐 쥔 경우).
inline constexpr uint32 SparksDictionaryRetryLimit = 5;
// 감시하는 Config 폴더 수다(엔진·프로젝트).
inline constexpr usize SparksDictionaryWatchCount = 2;

// 사전을 어디까지 내보내는지다(STD174). Text는 메모리 글자만(사람 없는 실행 — WriteText), File은
// 시작 때와 표시 뒤 파일을 쓰되 폴더를 감시하지 않고(시험 — 표시는 MarkStale·NoteChange로 넣는다),
// WatchedFile은 그에 더해 Config 폴더 감시를 연다(편집기).
enum class SparksDictionaryOutput : uint8 {
    Text,
    File,
    WatchedFile
};

// 감시 루트(Config 폴더) 기준 상대 경로가 사전 원천(`Tags`·`InputActions`와 그 아래)인지다
// (STD173). 구분자는 '/'다. 빈 경로(루트 자체)는 원천이 아니다.
bool IsSparksDictionarySourcePath(StringView path) noexcept;

// 셸 입력 액션 원천을 builder에 더한다: configs 폴더마다 `InputActions`(없는 폴더는 건너뛴다 —
// Tryout BuildGameStartConfig와 같은 `<엔진·프로젝트>/Config/InputActions`). 리터럴 사전
// 내보내기와 편집 World Sparks bridge(ScriptRuntime 38-EI6f3b.ko.md 32.128절 b-D2)가 같은 원천을
// 쓴다. 오류: 경로 합치기·원천 읽기·할당 실패.
Result<void> AddShellActionSources(Allocator& allocator,
                                   input::ActionNameDictionaryBuilder& builder,
                                   Span<const String> configs) noexcept;

// layout의 셸 Config 폴더(CollectShellConfigDirectories)에서 액션 이름 사전을 빌드한다(32.128절
// b-D2 — 편집 World Sparks bridge). 원천 오류는 report에 줄마다 쓰고 InvalidArgument다(out은
// 비었다). 그 밖의 오류: 경로·읽기·할당 실패.
//
// 사용 예:
//   input::ActionNameDictionary actions(allocator);
//   StringBuilder<1024> report(allocator);
//   if (auto built = BuildShellActionDictionary(allocator, layout, actions, report); !built) { ...
//   }
Result<void> BuildShellActionDictionary(Allocator& allocator, const ProjectLayout& layout,
                                        input::ActionNameDictionary& out,
                                        StringBuilderBase& report) noexcept;

// Sparks 리터럴 사전 내보내기다(Docs/Design/RocksStrata 34장 — ScriptRuntime 24장 h2-D5). 엔진을
// 띄우지 않으므로 엔진이 쓰는 같은 원천(등록된 C++ 태그, 엔진·프로젝트 Config/Tags·
// Config/InputActions, 호스트 설정 문맥)으로 사전을 짓고 `<Intermediate>/Sparks`에 쓴다. 원천
// 폴더를 감시해 바뀌면 지연 뒤 다시 쓴다.
//
// 사용 예(셸):
//   ShellSparksDictionary dictionary(allocator, assets.Session().Layout(), args.settings);
//   (void)dictionary.Start(headless ? SparksDictionaryOutput::Text
//                                   : SparksDictionaryOutput::WatchedFile);
//   ... 프레임마다 dictionary.Tick(seconds);
//
// 실패 규칙(STD174): 원천 오류·쓰기 실패는 Warning이고 파일은 그대로다(깨진 사전을 쓰지 않는다).
// 원천 오류는 원천이 다시 바뀔 때까지 기다리고, 그 밖의 실패는 지연 뒤 SparksDictionaryRetryLimit번
// 다시 해 본다.
// 수명: layout·settings는 이 객체보다 오래 산다. UI 스레드 전용이다(설정 문맥의 소유 스레드).
class ShellSparksDictionary final {
public:
    ShellSparksDictionary(Allocator& allocator, const ProjectLayout& layout,
                          const config::ConfigContext* settings) noexcept;
    ~ShellSparksDictionary() noexcept;

    ShellSparksDictionary(const ShellSparksDictionary&) = delete;
    ShellSparksDictionary& operator=(const ShellSparksDictionary&) = delete;

    // 원천 폴더 목록과 파일 자리를 정한다. File·WatchedFile이면 처음 쓰고, WatchedFile이면 그 전에
    // Config 폴더 감시를 연다(못 열면 Warning). 오류: 두 번 부르면 AlreadyExists, 할당 실패(원천·
    // 쓰기 실패는 Warning — 계속한다).
    Result<void> Start(SparksDictionaryOutput output) noexcept;

    // 원천이 바뀌었다고 표시한다(nowSeconds는 Tick과 같은 단조 초 — 감시가 부르고 시험도 부른다).
    void MarkStale(double nowSeconds) noexcept;

    // 감시 이벤트 하나를 받는다(Poll 콜백과 시험): 원천 경로(옛 경로 포함)의 바뀜, 원천을 덮는
    // Overflow(빈 경로·원천의 조상 경로), RootRemoved면 MarkStale(nowSeconds)이다. 표시했는지를
    // 돌려준다.
    bool NoteChange(const platform::DirectoryChange& change, double nowSeconds) noexcept;

    // 프레임 한 번이다: 감시 이벤트를 받아 표시하고, 마지막 표시 뒤 지연(또는 첫 표시 뒤 최대
    // 대기)이 지났으면 다시 쓴다. Text 실행은 아무것도 하지 않는다.
    void Tick(double nowSeconds) noexcept;

    // 지금 원천으로 사전 글자를 out에 쓴다(self-test·시험). 오류: Start 전 NotReady, 원천
    // 오류 InvalidArgument(보고는 Warning), 할당·설정 열거 오류.
    Result<void> WriteText(StringBuilderBase& out) noexcept;

    // 파일 경로다(Start 전이면 빈 값).
    StringView FilePath() const noexcept {
        return filePath_.View();
    }

    // 다시 쓰기를 기다리는 중인지다.
    bool IsStale() const noexcept {
        return stale_;
    }

    // 파일을 쓴 횟수다(내용이 같아 쓰지 않은 것은 세지 않는다 — 시험).
    uint32 WriteCount() const noexcept {
        return writes_;
    }

    // 원천 Config 폴더 수다(엔진·프로젝트 — 같은 폴더는 한 번, 시험).
    usize SourceCount() const noexcept {
        return configs_.Size();
    }

private:
    // 원천 폴더로 태그·액션 사전을 짓는다(원천 오류는 보고와 함께 Warning 뒤 InvalidArgument).
    Result<void> BuildSources(tags::TagDictionary& tags,
                              input::ActionNameDictionary& actions) noexcept;
    void OpenWatches() noexcept;
    void PollWatches(double nowSeconds) noexcept;
    // 사전을 지어 파일에 쓴다(실패는 Warning). 다시 해 볼 만한 실패(원천 오류 아님)면 false다.
    bool Export() noexcept;
    // Export 결과로 다시 해 보기를 정한다(nowSeconds가 없으면 다음 Tick이 표시한다).
    void AfterExport(bool settled) noexcept;

    Allocator& allocator_;
    const ProjectLayout& layout_;
    const config::ConfigContext* settings_ = nullptr;
    // 원천 Config 폴더다(엔진·프로젝트 — 같은 폴더는 한 번).
    Array<String> configs_;
    String directory_;
    String filePath_;
    platform::DirectoryWatcher watchers_[SparksDictionaryWatchCount];
    // Poll 실패를 알렸는지다(감시마다 — 성공하면 풀린다, 실패가 이어지는 동안 Warning 한 번).
    bool pollFailureNoted_[SparksDictionaryWatchCount] = {};
    // 마지막 표시 시각과 첫 표시 시각이다(stale_일 때).
    double staleSince_ = 0.0;
    double staleFirst_ = 0.0;
    uint32 writes_ = 0;
    // 이어진 다시 해 보기 수다(성공·원천 오류·포기에 0).
    uint32 retries_ = 0;
    SparksDictionaryOutput output_ = SparksDictionaryOutput::Text;
    bool started_ = false;
    bool stale_ = false;
    // 시각 없이(Start) 다시 해 보기가 정해졌다 — 다음 Tick이 표시한다.
    bool retryPending_ = false;
};

} // namespace rocks::editor
