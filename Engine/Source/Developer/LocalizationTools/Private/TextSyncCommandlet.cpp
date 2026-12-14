#include <LocalizationTools/TextSyncCommandlet.h>

#include <Core/Algorithms.h>
#include <Core/Error.h>
#include <Core/FileRead.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/CodeTextScan.h>
#include <LocalizationTools/TextSync.h>
#include <Platform/File.h>
#include <Projects/EngineDirectory.h>

namespace rocks {

namespace {

constexpr StringView CommandUsageText =
    "usage: text-sync [--root=<repository folder>] [--project=<project folder>] "
    "[--date=YYYY-MM-DD] [--check]\n";
constexpr StringView CommandRootOption = "--root=";
constexpr StringView CommandProjectOption = "--project=";
constexpr StringView CommandDateOption = "--date=";
constexpr StringView CommandCheckOption = "--check";

// 모듈 폴더 표시(`<폴더>.Build.cs`)와 플러그인 기술자 확장자다(7.3절 "루트와 모듈 찾기").
constexpr StringView CommandBuildRulesSuffix = ".Build.cs";
constexpr StringView CommandPluginExtension = ".rocksplugin";

// 읽는 소스 확장자다(대소문자 구분).
constexpr StringView CommandSourceExtensions[] = {".h", ".cpp", ".inl", ".mm"};

// 들어가지 않는 폴더 이름이다(시험 문구, 다른 엔진용 코드, 외부 코드).
constexpr StringView CommandSkippedFolders[] = {"Tests", "Extras", "ThirdParty"};

// 읽지 않는 모듈 이름의 끝이다: 어디서나 시험 모듈·시험 도구 모듈, `Programs` 아래에서는 측정
// 프로그램도(TextBench는 비용을 재려고 리터럴이 아닌 키로 Loc을 부른다).
constexpr StringView CommandProgramsFolder = "Programs";
constexpr StringView CommandSkippedModuleSuffixes[] = {"Tests", "TestFixtures"};
constexpr StringView CommandSkippedProgramSuffixes[] = {"Bench"};

// 폴더를 내려가는 깊이 상한이다(폴더 link 순환을 끝없이 따라가지 않는다).
constexpr usize CommandMaxFolderDepth = 32;

// 저장소·프로젝트 안의 자리다.
constexpr StringView CommandEngineFolder = "Engine";
constexpr StringView CommandEngineSourceFolders[] = {"Core/Source", "Engine/Source", "Programs"};
constexpr StringView CommandEnginePluginsFolder = "Engine/Plugins";
constexpr StringView CommandEngineLocalizationFolder = "Engine/Content/Localization";
constexpr StringView CommandSourceFolder = "Source";
constexpr StringView CommandPluginsFolder = "Plugins";
constexpr StringView CommandLocalizationFolder = "Content/Localization";

// 소스 파일 하나의 크기 상한이다(생성 표 같은 큰 파일도 들어간다).
constexpr uint64 CommandMaxSourceBytes = 64ull * 1024 * 1024;

// 출력 줄·경로 조립 버퍼의 처음 크기(넘치면 allocator로 자란다)와 엔진 폴더 버퍼 크기다.
constexpr usize CommandLineBytes = 512;
constexpr usize CommandPathBytes = 256;
constexpr usize CommandEngineDirectoryBytes = 4096;

// 오늘 날짜를 `YYYY-MM-DD`로 쓸 때 월·일의 십의 자리다.
constexpr int32 CommandDecimalRadix = 10;

bool CommandIsSeparator(char c) noexcept {
    return c == '/' || c == '\\';
}

// 경로의 마지막 이름이다.
StringView CommandLastName(StringView path) noexcept {
    usize start = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (CommandIsSeparator(path.Data()[index])) {
            start = index + 1;
        }
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

bool CommandHasSourceExtension(StringView name) noexcept {
    for (const StringView extension : CommandSourceExtensions) {
        if (name.EndsWith(extension, StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

bool CommandIsSkippedFolder(StringView name) noexcept {
    for (const StringView skipped : CommandSkippedFolders) {
        if (name == skipped) {
            return true;
        }
    }

    return false;
}

bool CommandIsSkippedModule(StringView name, bool programs) noexcept {
    for (const StringView suffix : CommandSkippedModuleSuffixes) {
        if (name.EndsWith(suffix, StringComparison::CaseSensitive)) {
            return true;
        }
    }

    for (const StringView suffix : CommandSkippedProgramSuffixes) {
        if (programs && name.EndsWith(suffix, StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

// 끝 구분자를 뗀 경로다.
StringView CommandTrimSeparators(StringView path) noexcept {
    usize end = path.ByteCount();
    while (end > 0 && CommandIsSeparator(path.Data()[end - 1])) {
        --end;
    }

    return path.SliceBytes(0, end);
}

// 명령 한 번의 실행이다.
class TextCommandRun {
public:
    explicit TextCommandRun(CommandletOutput& output) noexcept
        : allocator_(TextAllocator()), files_(platform::PhysicalFileSystem()), output_(output),
          repository_(allocator_), project_(allocator_), date_(allocator_), failedPath_(allocator_),
          roots_(allocator_), bytes_(allocator_) {
    }

    Result<int32> Run(Span<const StringView> args) noexcept {
        auto parsed = ParseArguments(args);
        if (!parsed || parsed.Value() != TextSyncCommandSuccess) {
            return parsed;
        }

        auto collected = Collect();
        if (!collected) {
            return Failed(collected.Error());
        }

        if (scanErrors_ != 0) {
            return Finish(CommandletStream::Error,
                          "text-sync: {} errors in code texts; no file was changed\n", scanErrors_);
        }

        TextSyncResult result;
        if (auto synced = SyncTextFiles(
                files_, Span<const TextSyncRoot>(roots_.Data(), roots_.Size()), date_.View(),
                result, check_ ? TextSyncMode::Check : TextSyncMode::Write);
            !synced) {
            return Failed(synced.Error());
        }

        return Report(result);
    }

private:
    template <typename... Args>
    Result<void> Print(CommandletStream stream, StringView format, const Args&... args) noexcept {
        StringBuilder<CommandLineBytes> line(allocator_);
        if (auto formatted = line.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        return output_.write(output_.context, stream, line.View());
    }

    // 마지막 줄을 쓰고 종료 코드 Failed를 돌려준다.
    template <typename... Args>
    Result<int32> Finish(CommandletStream stream, StringView format, const Args&... args) noexcept {
        if (auto printed = Print(stream, format, args...); !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextSyncCommandFailed);
    }

    // IO·할당 실패를 알린다(IO 실패면 그 경로와 함께).
    Result<int32> Failed(ErrorCode error) noexcept {
        if (!failedPath_.View().IsEmpty()) {
            return Finish(CommandletStream::Error, "text-sync: failed ({}) at {}\n",
                          StringView(ErrorCodeName(error)), Shown(failedPath_.View()));
        }

        return Finish(CommandletStream::Error, "text-sync: failed ({})\n",
                      StringView(ErrorCodeName(error)));
    }

    // IO 실패의 경로를 기억하고 그 실패를 돌려준다(Failed가 함께 알린다).
    Result<void> FailedAt(StringView path, ErrorCode error) noexcept {
        (void)failedPath_.TryAssign(path);
        return Result<void>::Failure(error);
    }

    Result<int32> Usage(StringView reason) noexcept {
        if (auto printed =
                Print(CommandletStream::Error, "text-sync: {}\n{}", reason, CommandUsageText);
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextSyncCommandUsage);
    }

    // 인자를 읽고 저장소 폴더·날짜를 정한다. 사용법 오류면 TextSyncCommandUsage다.
    Result<int32> ParseArguments(Span<const StringView> args) noexcept {
        bool rootGiven = false;
        bool projectGiven = false;
        bool dateGiven = false;
        for (const StringView arg : args) {
            const bool root = arg.StartsWith(CommandRootOption, StringComparison::CaseSensitive);
            const bool project =
                arg.StartsWith(CommandProjectOption, StringComparison::CaseSensitive);
            const bool date = arg.StartsWith(CommandDateOption, StringComparison::CaseSensitive);
            if (arg == CommandCheckOption) {
                if (check_) {
                    return Usage("--check is given twice");
                }

                check_ = true;
                continue;
            }

            if (!root && !project && !date) {
                return Usage("unknown argument");
            }

            bool& given = root ? rootGiven : (project ? projectGiven : dateGiven);
            const StringView option =
                root ? CommandRootOption : (project ? CommandProjectOption : CommandDateOption);
            const StringView value =
                arg.SliceBytes(option.ByteCount(), arg.ByteCount() - option.ByteCount());
            if (given) {
                return Usage("an option is given twice");
            }

            if (value.IsEmpty()) {
                return Usage("an option has an empty value");
            }

            given = true;
            String& target = root ? repository_ : (project ? project_ : date_);
            if (auto assigned = target.TryAssign(value); !assigned) {
                return Failed(assigned.Error());
            }
        }

        if (!rootGiven) {
            char engine[CommandEngineDirectoryBytes];
            auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
            if (!found) {
                return Usage("cannot find the engine folder; give --root=<repository folder>");
            }

            const StringView path = CommandTrimSeparators(StringView(engine, found.Value()));
            const StringView name = CommandLastName(path);
            usize parent = path.ByteCount() - name.ByteCount();
            while (parent > 0 && CommandIsSeparator(path.Data()[parent - 1])) {
                --parent;
            }

            if (parent == 0) {
                return Usage("the engine folder has no parent folder; give --root");
            }

            if (auto assigned = repository_.TryAssign(path.SliceBytes(0, parent)); !assigned) {
                return Failed(assigned.Error());
            }
        }

        bool engineExists = false;
        Array<String> names(allocator_);
        String engineFolder(allocator_);
        if (auto joined = JoinPath(repository_.View(), CommandEngineFolder, engineFolder);
            !joined) {
            return Failed(joined.Error());
        }

        if (auto listed = ListDirectoryFolders(files_, engineFolder.View(), names, engineExists);
            !listed) {
            (void)FailedAt(engineFolder.View(), listed.Error());
            return Failed(listed.Error());
        }

        if (!engineExists) {
            return Usage("the repository folder has no Engine folder");
        }

        // 잘못 적은 프로젝트 폴더를 빈 프로젝트로 넘기지 않는다.
        if (projectGiven) {
            bool projectExists = false;
            if (auto listed = ListDirectoryFolders(files_, project_.View(), names, projectExists);
                !listed) {
                (void)FailedAt(project_.View(), listed.Error());
                return Failed(listed.Error());
            }

            if (!projectExists) {
                return Usage("the project folder does not exist");
            }
        }

        if (!dateGiven) {
            int32 year = 0;
            int32 month = 0;
            int32 day = 0;
            DateTime::UtcNow().GetDate(year, month, day);
            StringBuilder<CommandPathBytes> today(allocator_);
            if (auto formatted = today.TryAppendFormat(
                    "{}-{}{}-{}{}", year, month / CommandDecimalRadix, month % CommandDecimalRadix,
                    day / CommandDecimalRadix, day % CommandDecimalRadix);
                !formatted) {
                return Failed(formatted.Error());
            }

            if (auto assigned = date_.TryAssign(today.View()); !assigned) {
                return Failed(assigned.Error());
            }
        }

        if (!IsValidTextSyncDate(date_.View())) {
            return Usage("--date must be a calendar date YYYY-MM-DD");
        }

        return Result<int32>::Success(TextSyncCommandSuccess);
    }

    Result<void> JoinPath(StringView directory, StringView name, String& out) const noexcept {
        StringBuilder<CommandPathBytes> path(allocator_);
        path.Append(directory);
        if (!directory.IsEmpty() &&
            !CommandIsSeparator(directory.Data()[directory.ByteCount() - 1])) {
            path.Append("/");
        }

        path.Append(name);
        if (auto built = path.Status(); !built) {
            return built;
        }

        return out.TryAssign(path.View());
    }

    // 모든 루트의 문구를 모은다(7.3절 "루트와 모듈 찾기" — 엔진, 엔진 플러그인, 프로젝트, 프로젝트
    // 플러그인 순).
    Result<void> Collect() noexcept {
        base_ = repository_.View();
        if (auto added = AddRoot(CommandEngineLocalizationFolder); !added) {
            return added;
        }

        for (const StringView folder : CommandEngineSourceFolders) {
            if (auto walked = Walk(folder, folder == CommandProgramsFolder, IndexNone, 0);
                !walked) {
                return walked;
            }
        }

        if (auto plugins = CollectPlugins(CommandEnginePluginsFolder); !plugins) {
            return plugins;
        }

        if (!project_.View().IsEmpty()) {
            base_ = project_.View();
            if (auto added = AddRoot(CommandLocalizationFolder); !added) {
                return added;
            }

            if (auto walked = Walk(CommandSourceFolder, false, IndexNone, 0); !walked) {
                return walked;
            }

            if (auto plugins = CollectPlugins(CommandPluginsFolder); !plugins) {
                return plugins;
            }
        }

        // 문구가 없는 모듈은 동기화에 넘기지 않는다(파일이 생기지 않으므로 이름 검사도 필요 없다).
        for (TextSyncRoot& root : roots_) {
            for (usize index = root.domains.Size(); index > 0; --index) {
                if (root.domains[index - 1].texts.IsEmpty()) {
                    if (auto removed = root.domains.TryRemoveAt(index - 1); !removed) {
                        return removed;
                    }
                }
            }
        }

        return Result<void>::Success();
    }

    // base_ 아래 relative Localization 폴더의 루트를 더한다.
    Result<void> AddRoot(StringView localization) noexcept {
        TextSyncRoot root;
        if (auto joined = JoinPath(base_, localization, root.localizationFolder); !joined) {
            return joined;
        }

        return roots_.TryPushBack(Move(root));
    }

    // folder(base_ 기준) 아래 플러그인(`<폴더 이름>.rocksplugin`이 있는 폴더 — 런타임
    // PluginCatalog와 같은 판정)을 이름 순으로 루트로 더하고 그 `Source`를 걷는다.
    Result<void> CollectPlugins(StringView folder) noexcept {
        Array<String> plugins(allocator_);
        if (auto found = FindPlugins(folder, plugins, 0); !found) {
            return found;
        }

        algo::Sort(plugins.View(), [](const String& left, const String& right) noexcept {
            const int compared = StringView::CompareBytes(CommandLastName(left.View()),
                                                          CommandLastName(right.View()));
            return compared != 0 ? compared < 0
                                 : StringView::CompareBytes(left.View(), right.View()) < 0;
        });

        for (const String& plugin : plugins) {
            String localization(allocator_);
            if (auto joined = JoinPath(plugin.View(), CommandLocalizationFolder, localization);
                !joined) {
                return joined;
            }

            if (auto added = AddRoot(localization.View()); !added) {
                return added;
            }

            String source(allocator_);
            if (auto joined = JoinPath(plugin.View(), CommandSourceFolder, source); !joined) {
                return joined;
            }

            if (auto walked = Walk(source.View(), false, IndexNone, 0); !walked) {
                return walked;
            }
        }

        return Result<void>::Success();
    }

    // 깊이 상한을 넘은 폴더를 오류로 알린다(들어가지 않는다).
    Result<void> TooDeep(StringView relative) noexcept {
        ++scanErrors_;
        return Print(CommandletStream::Error,
                     "{}: error: folders are nested deeper than {}; is there a folder link "
                     "cycle?\n",
                     relative, CommandMaxFolderDepth);
    }

    Result<void> FindPlugins(StringView relative, Array<String>& plugins, usize depth) noexcept {
        if (depth > CommandMaxFolderDepth) {
            return TooDeep(relative);
        }

        String full(allocator_);
        if (auto joined = JoinPath(base_, relative, full); !joined) {
            return joined;
        }

        Array<String> files(allocator_);
        bool exists = false;
        if (auto listed =
                ListDirectoryFiles(files_, full.View(), CommandPluginExtension, files, exists);
            !listed) {
            return FailedAt(full.View(), listed.Error());
        }

        if (!exists) {
            return Result<void>::Success();
        }

        const StringView name = CommandLastName(relative);
        for (const String& file : files) {
            const StringView fileName = CommandLastName(file.View());
            if (fileName.ByteCount() == name.ByteCount() + CommandPluginExtension.ByteCount() &&
                fileName.StartsWith(name, StringComparison::CaseSensitive)) {
                String plugin(allocator_);
                if (auto assigned = plugin.TryAssign(relative); !assigned) {
                    return assigned;
                }

                return plugins.TryPushBack(Move(plugin));
            }
        }

        Array<String> folders(allocator_);
        if (auto listed = ListDirectoryFolders(files_, full.View(), folders, exists); !listed) {
            return FailedAt(full.View(), listed.Error());
        }

        for (const String& folder : folders) {
            if (CommandIsSkippedFolder(folder.View())) {
                continue;
            }

            String child(allocator_);
            if (auto joined = JoinPath(relative, folder.View(), child); !joined) {
                return joined;
            }

            if (auto found = FindPlugins(child.View(), plugins, depth + 1); !found) {
                return found;
            }
        }

        return Result<void>::Success();
    }

    // relative(base_ 기준) 폴더를 걷는다. `<폴더>.Build.cs`가 있으면 그 폴더가 새 모듈(domain)이고,
    // 모듈 안의 소스 파일을 읽는다. domain은 바깥 모듈의 색인이다(없으면 IndexNone).
    Result<void> Walk(StringView relative, bool programs, usize domain, usize depth) noexcept {
        if (depth > CommandMaxFolderDepth) {
            return TooDeep(relative);
        }

        String full(allocator_);
        if (auto joined = JoinPath(base_, relative, full); !joined) {
            return joined;
        }

        Array<String> files(allocator_);
        bool exists = false;
        if (auto listed = ListDirectoryFiles(files_, full.View(), StringView(), files, exists);
            !listed) {
            return FailedAt(full.View(), listed.Error());
        }

        if (!exists) {
            return Result<void>::Success();
        }

        const StringView name = CommandLastName(relative);
        bool module = false;
        for (const String& file : files) {
            const StringView fileName = CommandLastName(file.View());
            module =
                module ||
                (fileName.ByteCount() == name.ByteCount() + CommandBuildRulesSuffix.ByteCount() &&
                 fileName.StartsWith(name, StringComparison::CaseSensitive) &&
                 fileName.EndsWith(CommandBuildRulesSuffix, StringComparison::CaseSensitive));
        }

        if (module) {
            if (CommandIsSkippedModule(name, programs)) {
                return Result<void>::Success();
            }

            ++modules_;

            TextSyncDomain added;
            if (auto assigned = added.name.TryAssign(name); !assigned) {
                return assigned;
            }

            TextSyncRoot& root = roots_[roots_.Size() - 1];
            domain = root.domains.Size();
            if (auto pushed = root.domains.TryPushBack(Move(added)); !pushed) {
                return pushed;
            }
        }

        if (domain != IndexNone) {
            for (const String& file : files) {
                const StringView fileName = CommandLastName(file.View());
                if (!CommandHasSourceExtension(fileName)) {
                    continue;
                }

                String path(allocator_);
                if (auto joined = JoinPath(relative, fileName, path); !joined) {
                    return joined;
                }

                if (auto scanned = ScanFile(file.View(), path.View(), domain); !scanned) {
                    return scanned;
                }
            }
        }

        Array<String> folders(allocator_);
        if (auto listed = ListDirectoryFolders(files_, full.View(), folders, exists); !listed) {
            return FailedAt(full.View(), listed.Error());
        }

        for (const String& folder : folders) {
            if (CommandIsSkippedFolder(folder.View())) {
                continue;
            }

            String child(allocator_);
            if (auto joined = JoinPath(relative, folder.View(), child); !joined) {
                return joined;
            }

            if (auto walked = Walk(child.View(), programs, domain, depth + 1); !walked) {
                return walked;
            }
        }

        return Result<void>::Success();
    }

    // 소스 파일 하나를 읽어 Loc 문구를 domain에 더하고 lexer 오류를 알린다. shown은 출력할 경로다.
    Result<void> ScanFile(StringView path, StringView shown, usize domain) noexcept {
        bool existed = false;
        if (auto read = ReadWholeFile(files_, path, CommandMaxSourceBytes, bytes_, existed);
            !read) {
            if (read.Error() != ErrorCode::CapacityExceeded) {
                return FailedAt(path, read.Error());
            }

            ++scanErrors_;
            return Print(CommandletStream::Error,
                         "{}: error: the source file is larger than {} bytes and is not read\n",
                         shown, CommandMaxSourceBytes);
        }

        CodeTextScanResult scan;
        if (auto scanned = ScanCodeTexts(
                StringView(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size()), scan);
            !scanned) {
            return scanned;
        }

        for (const CodeTextScanError& error : scan.errors) {
            ++scanErrors_;
            if (auto printed = Print(CommandletStream::Error, "{}:{}:{}: error: {}\n", shown,
                                     error.line, error.column, error.message.View());
                !printed) {
                return printed;
            }
        }

        TextSyncDomain& target = roots_[roots_.Size() - 1].domains[domain];
        for (const ScannedCodeText& found : scan.texts) {
            if (found.kind != ScannedCodeTextKind::Loc) {
                continue;
            }

            TextSyncText text;
            text.maxChars = found.maxChars;
            text.line = found.line;
            text.column = found.column;
            if (auto assigned = text.key.TryAssign(found.key.View()); !assigned) {
                return assigned;
            }

            if (auto assigned = text.source.TryAssign(found.source.View()); !assigned) {
                return assigned;
            }

            if (auto assigned = text.note.TryAssign(found.note.View()); !assigned) {
                return assigned;
            }

            if (auto assigned = text.file.TryAssign(shown); !assigned) {
                return assigned;
            }

            if (auto pushed = target.texts.TryPushBack(Move(text)); !pushed) {
                return pushed;
            }

            ++texts_;
        }

        return Result<void>::Success();
    }

    // 저장소·프로젝트 폴더 가운데 path를 담는 가장 긴 폴더 기준의 상대 경로다(없으면 그대로).
    StringView Shown(StringView path) const noexcept {
        const StringView bases[] = {project_.View(), repository_.View()};
        StringView best = path;
        usize bestBase = 0;
        for (const StringView base : bases) {
            if (base.IsEmpty() || path.ByteCount() <= base.ByteCount() ||
                !path.StartsWith(base, StringComparison::CaseSensitive)) {
                continue;
            }

            // 기준 폴더 이름 중간에서 자르지 않는다(`Root`와 `RootOther`).
            if (!CommandIsSeparator(base.Data()[base.ByteCount() - 1]) &&
                !CommandIsSeparator(path.Data()[base.ByteCount()])) {
                continue;
            }

            if (base.ByteCount() <= bestBase) {
                continue;
            }

            usize start = base.ByteCount();
            while (start < path.ByteCount() && CommandIsSeparator(path.Data()[start])) {
                ++start;
            }

            best = path.SliceBytes(start, path.ByteCount() - start);
            bestBase = base.ByteCount();
        }

        return best;
    }

    Result<int32> Report(const TextSyncResult& result) noexcept {
        for (const TextSyncDiagnostic& diagnostic : result.diagnostics) {
            const StringView severity = diagnostic.severity == TextSyncSeverity::Error
                                            ? StringView("error")
                                            : StringView("warning");
            auto printed =
                diagnostic.line == 0
                    ? Print(CommandletStream::Error, "{}: {}: {}\n", Shown(diagnostic.file.View()),
                            severity, diagnostic.message.View())
                    : Print(CommandletStream::Error, "{}:{}:{}: {}: {}\n",
                            Shown(diagnostic.file.View()), diagnostic.line, diagnostic.column,
                            severity, diagnostic.message.View());
            if (!printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        if (result.errorCount != 0) {
            return Finish(CommandletStream::Error,
                          "text-sync: {} errors in the texts or translation files; no file was "
                          "changed\n",
                          result.errorCount);
        }

        usize written = 0;
        usize removed = 0;
        for (const TextSyncChange& change : result.changes) {
            const bool write = change.kind == TextSyncChangeKind::Written;
            written += write ? 1 : 0;
            removed += write ? 0 : 1;
            const StringView verb =
                check_ ? (write ? StringView("would write") : StringView("would remove"))
                       : (write ? StringView("wrote") : StringView("removed"));
            if (auto printed =
                    Print(CommandletStream::Output, "{} {}\n", verb, Shown(change.path.View()));
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        for (const TextSyncCultureSummary& summary : result.cultures) {
            if (summary.added + summary.needsReview + summary.renamed + summary.retired +
                    summary.dropped + summary.revived ==
                0) {
                continue;
            }

            if (auto printed =
                    Print(CommandletStream::Output,
                          "{} {}: added {}, needs-review {}, renamed {}, retired {}, "
                          "dropped {}, revived {}\n",
                          Shown(summary.localizationFolder.View()), summary.culture.View(),
                          summary.added, summary.needsReview, summary.renamed, summary.retired,
                          summary.dropped, summary.revived);
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        if (auto printed = Print(CommandletStream::Output,
                                 "text-sync: {} modules, {} texts, {} written, {} removed\n",
                                 modules_, texts_, written, removed);
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        if (check_ && !result.changes.IsEmpty()) {
            return Finish(
                CommandletStream::Error,
                "text-sync: the translation files do not match the code; run text-sync\n");
        }

        return Result<int32>::Success(TextSyncCommandSuccess);
    }

    Allocator& allocator_;
    platform::FileSystem& files_;
    CommandletOutput& output_;
    String repository_;
    String project_;
    String date_;
    // IO 실패한 경로다(Failed가 알린다).
    String failedPath_;
    bool check_ = false;
    // 지금 걷는 루트의 기준 폴더(저장소 또는 프로젝트)다.
    StringView base_;
    Array<TextSyncRoot> roots_;
    Array<uint8> bytes_;
    usize modules_ = 0;
    usize texts_ = 0;
    usize scanErrors_ = 0;
};

} // namespace

Result<int32> RunTextSyncCommand(void*, Span<const StringView> args,
                                 CommandletOutput& output) noexcept {
    if (output.write == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    TextCommandRun run(output);
    return run.Run(args);
}

} // namespace rocks
