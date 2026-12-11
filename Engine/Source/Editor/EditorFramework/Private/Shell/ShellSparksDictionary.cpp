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

Result<void> ShellSparksDictionary::Start(bool writeFile) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 엔진 Config 다음 프로젝트 Config다(STD170 — 엔진 전용이면 둘이 같다).
    if (!layout_.EngineDirectory().IsEmpty()) {
        auto engineConfig = Path::Combine(allocator_, layout_.EngineDirectory(), "Config");
        if (!engineConfig) {
            return Result<void>::Failure(engineConfig.Error());
        }

        if (auto added = AddSource(engineConfig.Value().View()); !added) {
            return added;
        }
    }

    if (auto added = AddSource(layout_.ConfigDirectory()); !added) {
        return added;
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
    writeFile_ = writeFile;
    if (!writeFile_) {
        return Result<void>::Success();
    }

    OpenWatches();
    Export();
    return Result<void>::Success();
}

void ShellSparksDictionary::MarkStale(double nowSeconds) noexcept {
    stale_ = true;
    staleSince_ = nowSeconds;
}

void ShellSparksDictionary::Tick(double nowSeconds) noexcept {
    if (!writeFile_) {
        return;
    }

    PollWatches(nowSeconds);
    if (stale_ && nowSeconds - staleSince_ >= SparksDictionaryRefreshDelaySeconds) {
        stale_ = false;
        Export();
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
    tags::TagDictionaryBuilder tagBuilder(allocator_);
    if (auto natives = tagBuilder.TryAddRegisteredNatives(); !natives) {
        return natives;
    }

    input::ActionNameDictionaryBuilder actionBuilder(allocator_);
    for (const String& config : configs_) {
        if (auto added = AddSparksSourceDirectory(allocator_, tagBuilder, config.View(),
                                                  SparksTagSourceDirectoryName);
            !added) {
            return added;
        }

        if (auto added = AddSparksSourceDirectory(allocator_, actionBuilder, config.View(),
                                                  SparksActionSourceDirectoryName);
            !added) {
            return added;
        }
    }

    if (auto built = BuildSparksSource(allocator_, tagBuilder, tags, "tag"); !built) {
        return built;
    }

    return BuildSparksSource(allocator_, actionBuilder, actions, "input action");
}

bool ShellSparksDictionary::OnChange(const platform::DirectoryChange& change,
                                     void* context) noexcept {
    auto& self = *static_cast<ShellSparksDictionary*>(context);
    const StringView path(change.path, change.pathBytes);
    const StringView oldPath(change.oldPath, change.oldPathBytes);
    if (change.kind == platform::DirectoryChangeKind::Overflow ||
        change.kind == platform::DirectoryChangeKind::RootRemoved ||
        IsSparksDictionarySourcePath(path) || IsSparksDictionarySourcePath(oldPath)) {
        self.changed_ = true;
    }

    return true;
}

Result<void> ShellSparksDictionary::AddSource(StringView config) noexcept {
    if (config.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const String& known : configs_) {
        if (known.View() == config) {
            return Result<void>::Success();
        }
    }

    String copy(allocator_);
    if (auto assigned = copy.TryAssign(config); !assigned) {
        return assigned;
    }

    return configs_.TryPushBack(Move(copy));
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
    changed_ = false;
    for (platform::DirectoryWatcher& watcher : watchers_) {
        if (!watcher.IsOpen()) {
            continue;
        }

        bool rootRemoved = false;
        struct Visit {
            ShellSparksDictionary* self;
            bool* rootRemoved;
        } visit{this, &rootRemoved};
        const platform::FileStatus polled = watcher.Poll(
            [](const platform::DirectoryChange& change, void* context) noexcept {
                auto& state = *static_cast<Visit*>(context);
                if (change.kind == platform::DirectoryChangeKind::RootRemoved) {
                    *state.rootRemoved = true;
                }

                return OnChange(change, state.self);
            },
            &visit);
        if (!polled) {
            // 감시는 열린 채 다음 Poll이 Overflow부터 보낸다(DirectoryWatcher 계약).
            changed_ = true;
        }

        if (rootRemoved) {
            Log::Warning(LogEditorFramework,
                         "A Sparks dictionary source folder was removed; it is no longer watched");
            watcher.Close();
        }
    }

    if (changed_) {
        MarkStale(nowSeconds);
    }
}

void ShellSparksDictionary::Export() noexcept {
    tags::TagDictionary tags(allocator_);
    input::ActionNameDictionary actions(allocator_);
    if (auto built = BuildSources(tags, actions); !built) {
        // 원천 오류는 BuildSources가 보고했다. 파일은 그대로 둔다(STD174).
        if (built.Error() != ErrorCode::InvalidArgument) {
            Log::Warning(LogEditorFramework,
                         "The Sparks dictionary sources could not be read ({Error})",
                         ErrorCodeName(built.Error()));
        }

        return;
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
        return;
    }

    if (exported.Value().written) {
        ++writes_;
        Log::Info(LogEditorFramework, "The Sparks dictionary {Path} was written", filePath_.View());
    }
}

} // namespace rocks::editor
