#include "ShellSparksDictionary.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/Path.h>
#include <InputActions/ActionNameDictionary.h>
#include <InputActions/ActionNameDictionaryBuilder.h>
#include <Platform/File.h>
#include <SparksDictionaryExport/SparksDictionaryExport.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>

namespace rocks::editor {

namespace {

// 원천 보고 글자의 처음 크기다(오류 한 줄씩 — 넘으면 늘어난다).
constexpr usize SparksSourceReportBytes = 1024;

// path가 name 자체이거나 name 아래인지다.
bool IsUnderSparksSource(StringView path, StringView name) noexcept {
    if (!path.StartsWith(name)) {
        return false;
    }

    return path.ByteCount() == name.ByteCount() || path.Data()[name.ByteCount()] == '/';
}

// 원천 폴더 config/name을 builder에 더한다(없는 폴더는 건너뛴다).
template <class Builder>
Result<void> AddSparksSourceDirectory(Allocator& allocator, Builder& builder, StringView config,
                                      StringView name) noexcept {
    auto directory = Path::Combine(allocator, config, name);
    if (!directory) {
        return Result<void>::Failure(directory.Error());
    }

    return builder.TryAddDirectory(platform::PhysicalFileSystem(), directory.Value().View());
}

// 빌더 결과를 알린다: 원천 오류는 보고와 함께 Warning이다(STD174).
template <class Builder, class Dictionary>
Result<void> BuildSparksSource(Allocator& allocator, const Builder& builder, Dictionary& out,
                               StringView what) noexcept {
    StringBuilder<SparksSourceReportBytes> report(allocator);
    auto built = builder.TryBuild(out, report);
    if (!built && built.Error() == ErrorCode::InvalidArgument) {
        Log::Warning(LogEditorFramework,
                     "The Sparks dictionary was not refreshed: the {Source} sources have "
                     "errors:\n{Report}",
                     what, report.View());
    }

    return built;
}

} // namespace

Result<void> AddShellActionSources(Allocator& allocator,
                                   input::ActionNameDictionaryBuilder& builder,
                                   Span<const String> configs) noexcept {
    for (const String& config : configs) {
        if (auto added = AddSparksSourceDirectory(allocator, builder, config.View(),
                                                  SparksActionSourceDirectoryName);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> BuildShellActionDictionary(Allocator& allocator, const ProjectLayout& layout,
                                        input::ActionNameDictionary& out,
                                        StringBuilderBase& report) noexcept {
    Array<String> configs(allocator);
    if (auto collected = CollectShellConfigDirectories(allocator, layout, configs); !collected) {
        return collected;
    }

    input::ActionNameDictionaryBuilder builder(allocator);
    if (auto added = AddShellActionSources(allocator, builder, configs.View()); !added) {
        return added;
    }

    return builder.TryBuild(out, report);
}

namespace {

// Overflow 경로가 원천을 덮는지다: 빈 경로(루트 전체), 원천의 조상, 원천 자체나 그 아래.
bool OverflowCoversSparksSource(StringView path) noexcept {
    return path.IsEmpty() || IsUnderSparksSource(SparksTagSourceDirectoryName, path) ||
           IsUnderSparksSource(SparksActionSourceDirectoryName, path) ||
           IsSparksDictionarySourcePath(path);
}

// Poll 콜백 문맥이다.
struct SparksWatchVisit {
    ShellSparksDictionary* self = nullptr;
    double nowSeconds = 0.0;
    bool rootRemoved = false;
};

} // namespace

bool IsSparksDictionarySourcePath(StringView path) noexcept {
    return IsUnderSparksSource(path, SparksTagSourceDirectoryName) ||
           IsUnderSparksSource(path, SparksActionSourceDirectoryName);
}

ShellSparksDictionary::ShellSparksDictionary(Allocator& allocator, const ProjectLayout& layout,
                                             const config::ConfigContext* settings) noexcept
    : allocator_(allocator), layout_(layout), settings_(settings), configs_(allocator),
      directory_(allocator), filePath_(allocator) {
}

ShellSparksDictionary::~ShellSparksDictionary() noexcept {
    for (platform::DirectoryWatcher& watcher : watchers_) {
        watcher.Close();
    }
}

Result<void> ShellSparksDictionary::Start(SparksDictionaryOutput output) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 엔진 Config 다음 프로젝트 Config다(STD170 — 셸 태그 사전과 같은 목록, 40.12절 SN1b).
    if (auto collected = CollectShellConfigDirectories(allocator_, layout_, configs_); !collected) {
        return collected;
    }

    auto directory =
        Path::Combine(allocator_, layout_.IntermediateDirectory(), SparksDictionaryDirectoryName);
    if (!directory) {
        return Result<void>::Failure(directory.Error());
    }

    auto file = Path::Combine(allocator_, directory.Value().View(), SparksDictionaryFileName);
    if (!file) {
        return Result<void>::Failure(file.Error());
    }

    directory_ = Move(directory.Value());
    filePath_ = Move(file.Value());
    started_ = true;
    output_ = output;
    if (output_ == SparksDictionaryOutput::Text) {
        return Result<void>::Success();
    }

    // 감시를 먼저 연다(처음 쓰기와 감시 사이의 바뀜을 놓치지 않게).
    if (output_ == SparksDictionaryOutput::WatchedFile) {
        OpenWatches();
    }

    AfterExport(Export());
    return Result<void>::Success();
}

void ShellSparksDictionary::MarkStale(double nowSeconds) noexcept {
    if (!stale_) {
        staleFirst_ = nowSeconds;
    }

    stale_ = true;
    staleSince_ = nowSeconds;
}

bool ShellSparksDictionary::NoteChange(const platform::DirectoryChange& change,
                                       double nowSeconds) noexcept {
    const StringView path(change.path, change.pathBytes);
    const StringView oldPath(change.oldPath, change.oldPathBytes);
    bool relevant = false;
    switch (change.kind) {
    case platform::DirectoryChangeKind::Overflow:
        relevant = OverflowCoversSparksSource(path);
        break;
    case platform::DirectoryChangeKind::RootRemoved:
        relevant = true;
        break;
    default:
        relevant = IsSparksDictionarySourcePath(path) || IsSparksDictionarySourcePath(oldPath);
        break;
    }

    if (relevant) {
        MarkStale(nowSeconds);
    }

    return relevant;
}

void ShellSparksDictionary::Tick(double nowSeconds) noexcept {
    if (output_ == SparksDictionaryOutput::Text) {
        return;
    }

    if (output_ == SparksDictionaryOutput::WatchedFile) {
        PollWatches(nowSeconds);
    }

    if (retryPending_) {
        retryPending_ = false;
        MarkStale(nowSeconds);
    }

    if (stale_ && (nowSeconds - staleSince_ >= SparksDictionaryRefreshDelaySeconds ||
                   nowSeconds - staleFirst_ >= SparksDictionaryRefreshMaxWaitSeconds)) {
        stale_ = false;
        AfterExport(Export());
    }
}

Result<void> ShellSparksDictionary::WriteText(StringBuilderBase& out) noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    tags::TagDictionary tags(allocator_);
    input::ActionNameDictionary actions(allocator_);
    if (auto built = BuildSources(tags, actions); !built) {
        return built;
    }

    sparks::SparksDictionarySources sources;
    sources.tags = &tags;
    sources.actions = &actions;
    sources.settings = settings_;
    return sparks::WriteSparksDictionary(sources, out);
}

Result<void> ShellSparksDictionary::BuildSources(tags::TagDictionary& tags,
                                                 input::ActionNameDictionary& actions) noexcept {
    // 태그 원천은 셸 태그 사전(ShellTags)과 같은 함수로 더한다(40.12절 SN1b — 같은 번호).
    tags::TagDictionaryBuilder tagBuilder(allocator_);
    if (auto added = AddShellTagSources(allocator_, tagBuilder, configs_.View()); !added) {
        return added;
    }

    input::ActionNameDictionaryBuilder actionBuilder(allocator_);
    if (auto added = AddShellActionSources(allocator_, actionBuilder, configs_.View()); !added) {
        return added;
    }

    if (auto built = BuildSparksSource(allocator_, tagBuilder, tags, "tag"); !built) {
        return built;
    }

    return BuildSparksSource(allocator_, actionBuilder, actions, "input action");
}

void ShellSparksDictionary::OpenWatches() noexcept {
    for (usize index = 0; index < configs_.Size() && index < SparksDictionaryWatchCount; ++index) {
        const StringView config = configs_[index].View();
        if (const platform::FileStatus opened =
                watchers_[index].Open(config.Data(), config.ByteCount());
            !opened) {
            // 시작 때 쓴 사전으로 계속한다(STD173).
            Log::Warning(LogEditorFramework,
                         "Sparks dictionary sources under {Directory} are not watched: {Error}",
                         config, ErrorCodeName(FileErrorCode(opened)));
        }
    }
}

void ShellSparksDictionary::PollWatches(double nowSeconds) noexcept {
    for (usize index = 0; index < SparksDictionaryWatchCount; ++index) {
        platform::DirectoryWatcher& watcher = watchers_[index];
        if (!watcher.IsOpen()) {
            continue;
        }

        SparksWatchVisit visit{.self = this, .nowSeconds = nowSeconds};
        const platform::FileStatus polled = watcher.Poll(
            [](const platform::DirectoryChange& change, void* context) noexcept {
                auto& state = *static_cast<SparksWatchVisit*>(context);
                if (change.kind == platform::DirectoryChangeKind::RootRemoved) {
                    state.rootRemoved = true;
                }

                (void)state.self->NoteChange(change, state.nowSeconds);
                return true;
            },
            &visit);
        if (!polled) {
            // 감시는 열린 채 다음 Poll이 Overflow부터 보낸다(DirectoryWatcher 계약). 실패가
            // 이어져도 최대 대기가 다시 쓰기를 막지 않는다(STD173).
            if (!pollFailureNoted_[index]) {
                pollFailureNoted_[index] = true;
                Log::Warning(LogEditorFramework,
                             "Sparks dictionary sources under {Directory} could not be polled "
                             "({Error}); the dictionary is rebuilt from the folder",
                             configs_[index].View(), ErrorCodeName(FileErrorCode(polled)));
            }

            MarkStale(nowSeconds);
        } else {
            pollFailureNoted_[index] = false;
        }

        if (visit.rootRemoved) {
            Log::Warning(LogEditorFramework,
                         "The Sparks dictionary source folder {Directory} was removed; it is no "
                         "longer watched",
                         configs_[index].View());
            watcher.Close();
        }
    }
}

void ShellSparksDictionary::AfterExport(bool settled) noexcept {
    if (settled) {
        retries_ = 0;
        return;
    }

    if (retries_ >= SparksDictionaryRetryLimit) {
        Log::Warning(LogEditorFramework,
                     "The Sparks dictionary {Path} was not refreshed after {Count} retries; it is "
                     "tried again when its sources change",
                     filePath_.View(), retries_);
        retries_ = 0;
        return;
    }

    ++retries_;
    retryPending_ = true;
}

bool ShellSparksDictionary::Export() noexcept {
    tags::TagDictionary tags(allocator_);
    input::ActionNameDictionary actions(allocator_);
    if (auto built = BuildSources(tags, actions); !built) {
        // 원천 오류는 BuildSources가 보고했고 원천이 바뀔 때까지 기다린다. 파일은 그대로
        // 둔다(STD174).
        if (built.Error() == ErrorCode::InvalidArgument) {
            return true;
        }

        Log::Warning(LogEditorFramework,
                     "The Sparks dictionary sources could not be read ({Error})",
                     ErrorCodeName(built.Error()));
        return false;
    }

    sparks::SparksDictionarySources sources;
    sources.tags = &tags;
    sources.actions = &actions;
    sources.settings = settings_;
    auto exported =
        sparks::ExportSparksDictionary(platform::PhysicalFileSystem(), allocator_,
                                       directory_.View(), SparksDictionaryFileName, sources);
    if (!exported) {
        Log::Warning(LogEditorFramework,
                     "The Sparks dictionary {Path} could not be written ({Error})",
                     filePath_.View(), ErrorCodeName(exported.Error()));
        return false;
    }

    // notDurable(쓴 뒤 디스크 비우기 실패)은 보지 않는다 — 다음 실행이 다시 쓰는 사본이다.
    if (exported.Value().written) {
        ++writes_;
        Log::Info(LogEditorFramework, "The Sparks dictionary {Path} was written", filePath_.View());
    }

    return true;
}

} // namespace rocks::editor
