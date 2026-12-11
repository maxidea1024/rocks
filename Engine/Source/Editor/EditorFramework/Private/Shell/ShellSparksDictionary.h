#pragma once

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
} // namespace rocks::input

namespace rocks::tags {
class TagDictionary;
} // namespace rocks::tags

namespace rocks::editor {

// 사전 파일 자리다(Docs/Design/RocksStrata 34장 STD171 — `<Intermediate>/Sparks`).
inline constexpr StringView SparksDictionaryDirectoryName = "Sparks";
inline constexpr StringView SparksDictionaryFileName = "Project.sparkdict.json";
// 원천 폴더 이름이다(Config 아래 — STD170).
inline constexpr StringView SparksTagSourceDirectoryName = "Tags";
inline constexpr StringView SparksActionSourceDirectoryName = "InputActions";
// 마지막 원천 바뀜 뒤 다시 쓰기까지 기다리는 시간(초)이다(STD173 — 저장 한 번이 여러 이벤트로
// 온다).
inline constexpr double SparksDictionaryRefreshDelaySeconds = 0.5;
// 감시하는 Config 폴더 수다(엔진·프로젝트).
inline constexpr usize SparksDictionaryWatchCount = 2;

// 감시 루트(Config 폴더) 기준 상대 경로가 사전 원천(`Tags`·`InputActions`와 그 아래)인지다
// (STD173). 구분자는 '/'다. 빈 경로(루트 자체)는 원천이 아니다.
bool IsSparksDictionarySourcePath(StringView path) noexcept;

// Sparks 리터럴 사전 내보내기다(Docs/Design/RocksStrata 34장 — ScriptRuntime 24장 h2-D5). 엔진을
// 띄우지 않으므로 엔진이 쓰는 같은 원천(등록된 C++ 태그, 엔진·프로젝트 Config/Tags·
// Config/InputActions, 호스트 설정 문맥)으로 사전을 짓고 `<Intermediate>/Sparks`에 쓴다. 원천
// 폴더를 감시해 바뀌면 지연 뒤 다시 쓴다.
//
// 사용 예(셸):
//   ShellSparksDictionary dictionary(allocator, assets.Session().Layout(), args.settings);
//   (void)dictionary.Start(!headless);
//   ... 프레임마다 dictionary.Tick(seconds);
//
// 실패 규칙(STD174): 원천 오류·쓰기 실패는 Warning이고 파일은 그대로다(깨진 사전을 쓰지 않는다).
// 수명: layout·settings는 이 객체보다 오래 산다. UI 스레드 전용이다(설정 문맥의 소유 스레드).
class ShellSparksDictionary final {
public:
    ShellSparksDictionary(Allocator& allocator, const ProjectLayout& layout,
                          const config::ConfigContext* settings) noexcept;
    ~ShellSparksDictionary() noexcept;

    ShellSparksDictionary(const ShellSparksDictionary&) = delete;
    ShellSparksDictionary& operator=(const ShellSparksDictionary&) = delete;

    // 원천 폴더 목록과 파일 자리를 정한다. writeFile이면 Config 폴더 감시를 열고(못 열면 Warning)
    // 처음 쓴다. 두 번 부르면 AlreadyExists, 그 밖은 할당 실패다(원천·쓰기 실패는 Warning).
    Result<void> Start(bool writeFile) noexcept;

    // 원천이 바뀌었다고 표시한다(nowSeconds는 Tick과 같은 단조 초 — 감시가 부르고 시험도 부른다).
    void MarkStale(double nowSeconds) noexcept;

    // 프레임 한 번이다: 감시 이벤트를 받아 표시하고, 마지막 표시 뒤 지연이 지났으면 다시 쓴다.
    // 파일을 쓰지 않는 실행(Start(false))은 아무것도 하지 않는다.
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

private:
    static bool OnChange(const platform::DirectoryChange& change, void* context) noexcept;

    Result<void> AddSource(StringView config) noexcept;
    // 원천 폴더로 태그·액션 사전을 짓는다(원천 오류는 보고와 함께 Warning 뒤 InvalidArgument).
    Result<void> BuildSources(tags::TagDictionary& tags,
                              input::ActionNameDictionary& actions) noexcept;
    void OpenWatches() noexcept;
    void PollWatches(double nowSeconds) noexcept;
    // 사전을 지어 파일에 쓴다(실패는 Warning).
    void Export() noexcept;

    Allocator& allocator_;
    const ProjectLayout& layout_;
    const config::ConfigContext* settings_ = nullptr;
    // 원천 Config 폴더다(엔진·프로젝트 — 같은 폴더는 한 번).
    Array<String> configs_;
    String directory_;
    String filePath_;
    platform::DirectoryWatcher watchers_[SparksDictionaryWatchCount];
    double staleSince_ = 0.0;
    uint32 writes_ = 0;
    bool started_ = false;
    bool writeFile_ = false;
    bool stale_ = false;
    // Poll 콜백이 표시를 모은다(시각은 Poll 뒤 한 번 적는다).
    bool changed_ = false;
};

} // namespace rocks::editor
