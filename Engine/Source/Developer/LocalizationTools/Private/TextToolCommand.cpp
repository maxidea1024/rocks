#include "TextToolCommand.h"

#include "BuildRuleScan.h"
#include "CodeTextRules.h"
#include "StableIdTypes.h"

#include <Core/Algorithms.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Text/Path.h>
#include <Core/Time/DateTime.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/CodeTextScan.h>
#include <LocalizationTools/TextSync.h>
#include <Platform/Fatal.h>
#include <Platform/Path.h>
#include <Projects/DescriptorValues.h>
#include <Projects/EngineDirectory.h>
#include <Projects/PluginDescriptor.h>
#include <Projects/ProjectDescriptor.h>
#include <Projects/ProjectLocation.h>
#include <TextCatalog/CatalogFiles.h>

namespace rocks {

namespace {

constexpr StringView ToolRootOption = "--root=";
constexpr StringView ToolProjectOption = "--project=";

// 모듈 폴더 표시(`<폴더>.Build.cs`)다(7.3절 "루트와 모듈 찾기").
constexpr StringView ToolBuildRulesSuffix = ".Build.cs";

// 모듈 폴더의 안정 ID 등록 파일 이름 끝이다(`<폴더>.rocksids.json` — 7.3절 "LZ5a2d2a 구현 규칙").
constexpr StringView ToolStableIdsSuffix = ".rocksids.json";

// 읽는 소스 확장자다(대소문자 구분). 빌드 규칙은 묶음 문구(앱 이름 — 6.6절)를 적는다.
constexpr StringView ToolSourceExtensions[] = {".h", ".cpp", ".inl", ".mm", ToolBuildRulesSuffix};

// 다른 파일이 포함하는 소스 확장자다(인자 대조가 상수를 찾는 곳).
constexpr StringView ToolHeaderExtensions[] = {".h", ".inl"};

// 들어가지 않는 폴더 이름이다(시험 문구, 다른 엔진용 코드, 외부 코드).
constexpr StringView ToolSkippedFolders[] = {"Tests", "Extras", "ThirdParty"};

// `Programs` 아래에서 읽지 않는 실행 파일 이름의 끝이다: 시험 실행 파일과 측정 프로그램(TextBench는
// 비용을 재려고 리터럴이 아닌 키로 Loc을 부른다). 다른 시험 전용 모듈은 규칙의 TestOnly 선언으로
// 가린다(BuildRuleScan.h).
constexpr StringView ToolProgramsFolder = "Programs";
constexpr StringView ToolSkippedProgramSuffixes[] = {"Tests", "Bench"};

// 오늘 날짜를 `YYYY-MM-DD`로 쓸 때 월·일의 십의 자리와 조립 버퍼 크기다.
constexpr int32 ToolDecimalRadix = 10;
constexpr usize ToolDateBytes = 16;
constexpr char ToolPathSeparator = '/';

// 저장소·프로젝트 안의 자리다.
constexpr StringView ToolEngineFolder = "Engine";
constexpr StringView ToolEngineSourceFolders[] = {"Core/Source", "Engine/Source", "Programs"};
// 엔진 소스에서 도구 모듈(종류 Developer·Editor)의 폴더다(7.6절 "LZ5b2b 구현 규칙" — 폴더와 모듈
// 종류가 같음은 정책 module-type-group이 지킨다).
constexpr StringView ToolEngineToolFolders[] = {"Core/Source/Developer/", "Core/Source/Editor/",
                                                "Engine/Source/Developer/",
                                                "Engine/Source/Editor/"};
constexpr StringView ToolEnginePluginsFolder = "Engine/Plugins";
constexpr StringView ToolEngineLocalizationFolder = "Engine/Content/Localization";
constexpr StringView ToolSourceFolder = "Source";
constexpr StringView ToolPluginsFolder = "Plugins";
constexpr StringView ToolLocalizationFolder = "Content/Localization";
// 루트의 Localization 폴더에서 Content 폴더를 얻으려고 떼는 끝이다(ToolLocalizationFolder의 마지막
// 구성 요소 — 7.3절 "LZ5c3d1 구현 규칙").
constexpr StringView ToolLocalizationSuffix = "/Localization";
// 엔진·프로젝트 루트의 에셋 마운트 이름과 플러그인 마운트의 접두다(AssetSystem 4.8절).
constexpr StringView ToolEngineMountName = "/Engine";
constexpr StringView ToolGameMountName = "/Game";
constexpr StringView ToolMountPrefix = "/";
// 작업 폴더를 읽는 처음 버퍼 크기다(모자라면 OS가 알려 준 길이로 다시 읽는다).
constexpr usize ToolWorkingFolderBytes = 1024;

// 소스 파일 하나의 크기 상한이다(생성 표 같은 큰 파일도 들어간다).
constexpr uint64 ToolMaxSourceBytes = 64ull * 1024 * 1024;

// 경로 조립 버퍼의 처음 크기(넘치면 allocator로 자란다)와 엔진 폴더 버퍼 크기다.
constexpr usize ToolPathBytes = 256;
constexpr usize ToolEngineDirectoryBytes = 4096;

bool ToolIsSeparator(char c) noexcept {
    return c == '/' || c == '\\';
}

// 경로의 마지막 이름이다.
StringView ToolLastName(StringView path) noexcept {
    usize start = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (ToolIsSeparator(path.Data()[index])) {
            start = index + 1;
        }
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

bool ToolHasSourceExtension(StringView name) noexcept {
    for (const StringView extension : ToolSourceExtensions) {
        if (name.EndsWith(extension, StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

bool ToolIsSkippedFolder(StringView name) noexcept {
    for (const StringView skipped : ToolSkippedFolders) {
        if (name == skipped) {
            return true;
        }
    }

    return false;
}

bool ToolIsSkippedProgram(StringView name) noexcept {
    for (const StringView suffix : ToolSkippedProgramSuffixes) {
        if (name.EndsWith(suffix, StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

// 끝 구분자를 뗀 경로다.
StringView ToolTrimSeparators(StringView path) noexcept {
    usize end = path.ByteCount();
    while (end > 0 && ToolIsSeparator(path.Data()[end - 1])) {
        --end;
    }

    return path.SliceBytes(0, end);
}

// path의 부모 폴더다(끝 구분자는 뗀다). 없으면 빈 값이다.
StringView ToolParentFolder(StringView path) noexcept {
    const StringView trimmed = ToolTrimSeparators(path);
    return ToolTrimSeparators(
        trimmed.SliceBytes(0, trimmed.ByteCount() - ToolLastName(trimmed).ByteCount()));
}

} // namespace

TextToolInvariant::TextToolInvariant() noexcept : file(TextAllocator()), source(TextAllocator()) {
}

TextToolCommand::TextToolCommand(StringView name, StringView usage,
                                 CommandletOutput& output) noexcept
    : TextToolCommand(name, usage, output, platform::PhysicalFileSystem()) {
}

TextToolCommand::TextToolCommand(StringView name, StringView usage, CommandletOutput& output,
                                 platform::FileSystem& files) noexcept
    : allocator_(TextAllocator()), files_(files), output_(output), name_(name), usage_(usage),
      repository_(allocator_), project_(allocator_), engineDirectory_(allocator_),
      failedPath_(allocator_), toolModules_(allocator_), roots_(allocator_),
      metadataModules_(allocator_), pluginNames_(allocator_), invariants_(allocator_),
      formats_(allocator_), shownDiagnostics_(allocator_), bytes_(allocator_) {
}

Result<int32> TextToolCommand::Failed(ErrorCode error) noexcept {
    if (!failedPath_.View().IsEmpty()) {
        return Finish(CommandletStream::Error, "{}: failed ({}) at {}\n", name_,
                      StringView(ErrorCodeName(error)), Shown(failedPath_.View()));
    }

    return Finish(CommandletStream::Error, "{}: failed ({})\n", name_,
                  StringView(ErrorCodeName(error)));
}

Result<void> TextToolCommand::FailedAt(StringView path, ErrorCode error) noexcept {
    (void)failedPath_.TryAssign(path);
    return Result<void>::Failure(error);
}

Result<int32> TextToolCommand::Usage(StringView reason) noexcept {
    if (auto printed = Print(CommandletStream::Error, "{}: {}\n{}", name_, reason, usage_);
        !printed) {
        return Result<int32>::Failure(printed.Error());
    }

    return Result<int32>::Success(TextToolExitUsage);
}

Result<int32> TextToolCommand::TakeRootOption(StringView arg, bool& taken) noexcept {
    const bool root = arg.StartsWith(ToolRootOption, StringComparison::CaseSensitive);
    const bool project = arg.StartsWith(ToolProjectOption, StringComparison::CaseSensitive);
    taken = root || project;
    if (!taken) {
        return Result<int32>::Success(TextToolExitSuccess);
    }

    bool& given = root ? rootGiven_ : projectGiven_;
    const StringView option = root ? ToolRootOption : ToolProjectOption;
    const StringView value =
        arg.SliceBytes(option.ByteCount(), arg.ByteCount() - option.ByteCount());
    if (given) {
        return Usage("an option is given twice");
    }

    if (value.IsEmpty()) {
        return Usage("an option has an empty value");
    }

    given = true;
    String& target = root ? repository_ : project_;
    if (auto assigned = target.TryAssign(value); !assigned) {
        return Failed(assigned.Error());
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

Result<int32> TextToolCommand::ResolveRoots() noexcept {
    if (!rootGiven_) {
        char engine[ToolEngineDirectoryBytes];
        auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
        if (!found) {
            return Usage("cannot find the engine folder; give --root=<repository folder>");
        }

        const StringView parent = ToolParentFolder(StringView(engine, found.Value()));
        if (parent.IsEmpty()) {
            return Usage("the engine folder has no parent folder; give --root");
        }

        if (auto assigned = repository_.TryAssign(parent); !assigned) {
            return Failed(assigned.Error());
        }
    }

    bool engineExists = false;
    Array<String> names(allocator_);
    String engineFolder(allocator_);
    if (auto joined = JoinPath(repository_.View(), ToolEngineFolder, engineFolder); !joined) {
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
    if (projectGiven_) {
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

    return Result<int32>::Success(TextToolExitSuccess);
}

Result<void> TextToolCommand::JoinPath(StringView directory, StringView name,
                                       String& out) const noexcept {
    StringBuilder<ToolPathBytes> path(allocator_);
    path.Append(directory);
    if (!directory.IsEmpty() && !ToolIsSeparator(directory.Data()[directory.ByteCount() - 1])) {
        path.Append("/");
    }

    path.Append(name);
    if (auto built = path.Status(); !built) {
        return built;
    }

    return out.TryAssign(path.View());
}

Result<void> TextToolCommand::MountName(usize root, String& out) const noexcept {
    if (root == EngineRoot) {
        return out.TryAssign(ToolEngineMountName);
    }

    if (root == projectRoot_) {
        return out.TryAssign(ToolGameMountName);
    }

    if (auto assigned = out.TryAssign(ToolMountPrefix); !assigned) {
        return assigned;
    }

    return out.TryAppend(pluginNames_[root].View());
}

Result<void> TextToolCommand::ContentFolder(usize root, String& out) const noexcept {
    const StringView localization = roots_[root].localizationFolder.View();
    ROCKS_ASSERT(localization.EndsWith(ToolLocalizationSuffix, StringComparison::CaseSensitive));
    const StringView content =
        localization.SliceBytes(0, localization.ByteCount() - ToolLocalizationSuffix.ByteCount());
    auto kind = Path::Root(content);
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    if (kind.Value() != PathRoot::Relative) {
        return out.TryAssign(content);
    }

    // 상대 경로(`--root=.` 등)는 현재 작업 폴더 기준 절대 경로로 바꾼다(버퍼가 모자라면 알려 준
    // 길이로 한 번 더 읽는다).
    Array<char> working(allocator_);
    usize bytes = 0;
    for (usize capacity = ToolWorkingFolderBytes;;) {
        if (auto sized = working.TryResize(capacity); !sized) {
            return sized;
        }

        const platform::FileStatus got = platform::GetStandardDirectory(
            platform::StandardDirectory::Working, working.Data(), working.Size(), bytes);
        if (got) {
            break;
        }

        const ErrorCode error = FileErrorCode(got);
        if (error != ErrorCode::Overflow || capacity > bytes) {
            return Result<void>::Failure(error);
        }

        capacity = bytes + 1;
    }

    auto absolute = Path::MakeAbsolute(allocator_, StringView(working.Data(), bytes), content);
    if (!absolute) {
        return Result<void>::Failure(absolute.Error());
    }

    return out.TryAssign(absolute.Value().View());
}

Result<void> TextToolCommand::Collect(bool invariants) noexcept {
    collectInvariants_ = invariants;
    walkCode_ = true;
    return Gather();
}

Result<void> TextToolCommand::CollectRoots() noexcept {
    walkCode_ = false;
    return Gather();
}

Result<void> TextToolCommand::UseDirectories(StringView engineDirectory,
                                             StringView projectDirectory) noexcept {
    if (engineDirectory.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = engineDirectory_.TryAssign(engineDirectory); !assigned) {
        return assigned;
    }

    if (auto assigned = repository_.TryAssign(ToolParentFolder(engineDirectory)); !assigned) {
        return assigned;
    }

    return project_.TryAssign(projectDirectory);
}

Result<void> TextToolCommand::WarnUncookedFolders(const Array<String>& skipped,
                                                  const Array<String>& pseudoFolders,
                                                  usize& warnings) noexcept {
    for (const String& folder : pseudoFolders) {
        ++warnings;
        if (auto reported = PrintDiagnostic(
                false, folder.View(), 0, 0,
                "the folder is a pseudo culture; it is not cooked (pseudo text is generated from "
                "the source text at run time)");
            !reported) {
            return reported;
        }
    }

    for (const String& folder : skipped) {
        ++warnings;
        if (auto reported = PrintDiagnostic(
                false, folder.View(), 0, 0,
                "the folder name is not a normalized culture tag; it is not cooked (and not read "
                "at run time)");
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> TextToolCommand::Gather() noexcept {
    const bool direct = !engineDirectory_.View().IsEmpty();
    if (direct && walkCode_) {
        platform::Fatal("The text tool cannot gather code texts without a repository folder");
    }

    base_ = direct ? engineDirectory_.View() : repository_.View();
    if (auto added =
            AddRoot(direct ? ToolLocalizationFolder : ToolEngineLocalizationFolder, StringView());
        !added) {
        return added;
    }

    for (const StringView folder : ToolEngineSourceFolders) {
        if (!walkCode_) {
            break;
        }

        if (auto walked = Walk(folder, folder == ToolProgramsFolder, IndexNone, 0); !walked) {
            return walked;
        }
    }

    if (auto plugins = CollectPlugins(direct ? ToolPluginsFolder : ToolEnginePluginsFolder);
        !plugins) {
        return plugins;
    }

    if (!project_.View().IsEmpty()) {
        base_ = project_.View();
        projectRoot_ = roots_.Size();
        if (auto added = AddRoot(ToolLocalizationFolder, StringView()); !added) {
            return added;
        }

        if (walkCode_) {
            if (auto read = ReadProjectModules(); !read) {
                return read;
            }

            if (auto walked = Walk(ToolSourceFolder, false, IndexNone, 0); !walked) {
                return walked;
            }
        }

        if (auto plugins = CollectPlugins(ToolPluginsFolder); !plugins) {
            return plugins;
        }

        if (walkCode_) {
            if (auto scripts = CollectScripts(); !scripts) {
                return scripts;
            }
        }
    }

    // 문구가 없는 모듈은 넘기지 않는다(파일이 생기지 않으므로 이름 검사도 필요 없다).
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

Result<void> TextToolCommand::AddRoot(StringView localization, StringView plugin) noexcept {
    TextSyncRoot root;
    if (auto joined = JoinPath(base_, localization, root.localizationFolder); !joined) {
        return joined;
    }

    String name(allocator_);
    if (auto assigned = name.TryAssign(plugin); !assigned) {
        return assigned;
    }

    if (auto pushed = pluginNames_.TryPushBack(Move(name)); !pushed) {
        return pushed;
    }

    if (auto pushed = metadataModules_.TryPushBack(Array<MetadataGatherModule>(allocator_));
        !pushed) {
        return pushed;
    }

    return roots_.TryPushBack(Move(root));
}

Result<void> TextToolCommand::CollectPlugins(StringView folder) noexcept {
    Array<String> plugins(allocator_);
    if (auto found = FindPlugins(folder, plugins, 0); !found) {
        return found;
    }

    algo::Sort(plugins.View(), [](const String& left, const String& right) noexcept {
        const int compared =
            StringView::CompareBytes(ToolLastName(left.View()), ToolLastName(right.View()));
        return compared != 0 ? compared < 0
                             : StringView::CompareBytes(left.View(), right.View()) < 0;
    });

    for (const String& plugin : plugins) {
        String localization(allocator_);
        if (auto joined = JoinPath(plugin.View(), ToolLocalizationFolder, localization); !joined) {
            return joined;
        }

        if (auto added = AddRoot(localization.View(), ToolLastName(plugin.View())); !added) {
            return added;
        }

        if (!walkCode_) {
            continue;
        }

        // 플러그인 기술자(FindPlugins가 찾은 `<폴더 이름>.rocksplugin`)다.
        StringBuilder<ToolPathBytes> descriptor(allocator_);
        descriptor.AppendFormat("{}/{}{}", plugin.View(), ToolLastName(plugin.View()),
                                PluginDescriptorExtension);
        String descriptorPath(allocator_);
        if (auto built = descriptor.Status(); !built) {
            return built;
        }

        if (auto joined = JoinPath(base_, descriptor.View(), descriptorPath); !joined) {
            return joined;
        }

        if (auto read = ReadToolModules<PluginDescriptor>(descriptorPath.View()); !read) {
            return read;
        }

        String source(allocator_);
        if (auto joined = JoinPath(plugin.View(), ToolSourceFolder, source); !joined) {
            return joined;
        }

        if (auto walked = Walk(source.View(), false, IndexNone, 0); !walked) {
            return walked;
        }
    }

    return Result<void>::Success();
}

// 기술자는 Projects가 물리 파일 시스템에서 읽는다(files_는 쓰기 추적용 wrapper라 같은 파일이다).
template <typename Descriptor>
Result<void> TextToolCommand::ReadToolModules(StringView path) noexcept {
    toolModules_.Clear();
    Descriptor descriptor;
    if (auto read = descriptor.TryRead(path); !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        // 이유 문구는 `<경로>: <이유>`다. 경로는 진단 꼴로 다시 적는다.
        StringView reason = descriptor.ErrorText();
        constexpr StringView separator = ": ";
        if (reason.StartsWith(path, StringComparison::CaseSensitive) &&
            reason.ByteCount() > path.ByteCount() + separator.ByteCount()) {
            const usize start = path.ByteCount() + separator.ByteCount();
            reason = reason.SliceBytes(start, reason.ByteCount() - start);
        }

        ++scanErrors_;
        return PrintDiagnostic(true, path, 0, 0, reason);
    }

    for (usize index = 0; index < descriptor.ModuleCount(); ++index) {
        const ModuleDescriptor& module = descriptor.Module(index);
        if (module.type != DescriptorModuleType::Developer &&
            module.type != DescriptorModuleType::Editor &&
            module.type != DescriptorModuleType::UncookedOnly) {
            continue;
        }

        String name(allocator_);
        if (auto assigned = name.TryAssign(module.name); !assigned) {
            return assigned;
        }

        if (auto pushed = toolModules_.TryPushBack(Move(name)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> TextToolCommand::ReadProjectModules() noexcept {
    toolModules_.Clear();
    String directory(allocator_);
    String name(allocator_);
    if (auto resolved = ResolveProjectArgument(project_.View(), directory, name); !resolved) {
        // 기술자가 없는 프로젝트 폴더다: 모든 모듈을 게임 모듈로 본다(7.6절 "LZ5b2b 구현 규칙").
        return resolved.Error() == ErrorCode::NotFound
                   ? Result<void>::Success()
                   : FailedAt(project_.View(), resolved.Error());
    }

    if (auto appended = name.TryAppend(ProjectDescriptorExtension); !appended) {
        return appended;
    }

    String path(allocator_);
    if (auto joined = JoinPath(project_.View(), name.View(), path); !joined) {
        return joined;
    }

    return ReadToolModules<ProjectDescriptor>(path.View());
}

TextDomainUse TextToolCommand::ModuleUse(StringView relative, StringView name,
                                         bool programs) const noexcept {
    if (roots_.Size() - 1 == EngineRoot) {
        if (programs) {
            return TextDomainUse::Tools;
        }

        for (const StringView folder : ToolEngineToolFolders) {
            if (relative.StartsWith(folder, StringComparison::CaseSensitive)) {
                return TextDomainUse::Tools;
            }
        }

        return TextDomainUse::Game;
    }

    for (const String& module : toolModules_) {
        if (module.View() == name) {
            return TextDomainUse::Tools;
        }
    }

    return TextDomainUse::Game;
}

Result<void> TextToolCommand::TooDeep(StringView relative) noexcept {
    ++scanErrors_;
    String full(allocator_);
    if (auto joined = JoinPath(base_, relative, full); !joined) {
        return joined;
    }

    return Print(CommandletStream::Error,
                 "{}: error: folders are nested deeper than {}; is there a folder link "
                 "cycle?\n",
                 Shown(full.View()), MaxFolderDepth);
}

// relative(base_ 기준) 아래 플러그인(`<폴더 이름>.rocksplugin`이 있는 폴더 — 런타임 PluginCatalog와
// 같은 판정)을 찾는다. 플러그인 폴더 안은 더 찾지 않는다.
Result<void> TextToolCommand::FindPlugins(StringView relative, Array<String>& plugins,
                                          usize depth) noexcept {
    if (depth > MaxFolderDepth) {
        return TooDeep(relative);
    }

    String full(allocator_);
    if (auto joined = JoinPath(base_, relative, full); !joined) {
        return joined;
    }

    Array<String> files(allocator_);
    bool exists = false;
    if (auto listed =
            ListDirectoryFiles(files_, full.View(), PluginDescriptorExtension, files, exists);
        !listed) {
        return FailedAt(full.View(), listed.Error());
    }

    if (!exists) {
        return Result<void>::Success();
    }

    const StringView name = ToolLastName(relative);
    for (const String& file : files) {
        const StringView fileName = ToolLastName(file.View());
        if (fileName.ByteCount() == name.ByteCount() + PluginDescriptorExtension.ByteCount() &&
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
        if (ToolIsSkippedFolder(folder.View())) {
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
Result<void> TextToolCommand::Walk(StringView relative, bool programs, usize domain,
                                   usize depth) noexcept {
    if (depth > MaxFolderDepth) {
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

    const StringView name = ToolLastName(relative);
    const String* rules = nullptr;
    for (const String& file : files) {
        const StringView fileName = ToolLastName(file.View());
        if (fileName.ByteCount() == name.ByteCount() + ToolBuildRulesSuffix.ByteCount() &&
            fileName.StartsWith(name, StringComparison::CaseSensitive) &&
            fileName.EndsWith(ToolBuildRulesSuffix, StringComparison::CaseSensitive)) {
            rules = &file;
            break;
        }
    }

    if (rules != nullptr) {
        if (programs && ToolIsSkippedProgram(name)) {
            return Result<void>::Success();
        }

        String rulesPath(allocator_);
        if (auto joined = JoinPath(relative, ToolLastName(rules->View()), rulesPath); !joined) {
            return joined;
        }

        auto testOnly = ReadTestOnly(rules->View(), rulesPath.View());
        if (!testOnly) {
            return Result<void>::Failure(testOnly.Error());
        }

        if (testOnly.Value()) {
            return Result<void>::Success();
        }

        ++modules_;

        TextSyncDomain added;
        added.use = ModuleUse(relative, name, programs);
        if (auto assigned = added.name.TryAssign(name); !assigned) {
            return assigned;
        }

        TextSyncRoot& root = roots_[roots_.Size() - 1];
        domain = root.domains.Size();
        if (auto pushed = root.domains.TryPushBack(Move(added)); !pushed) {
            return pushed;
        }

        for (const String& file : files) {
            const StringView fileName = ToolLastName(file.View());
            if (!collectMetadata_ ||
                fileName.ByteCount() != name.ByteCount() + ToolStableIdsSuffix.ByteCount() ||
                !fileName.StartsWith(name, StringComparison::CaseSensitive) ||
                !fileName.EndsWith(ToolStableIdsSuffix, StringComparison::CaseSensitive)) {
                continue;
            }

            String path(allocator_);
            if (auto joined = JoinPath(relative, fileName, path); !joined) {
                return joined;
            }

            if (auto read = ReadIdsFile(file.View(), path.View(), name); !read) {
                return read;
            }
        }
    }

    if (domain != IndexNone) {
        for (const String& file : files) {
            const StringView fileName = ToolLastName(file.View());
            if (!ToolHasSourceExtension(fileName)) {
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
        if (ToolIsSkippedFolder(folder.View())) {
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

// 모듈 규칙 파일 하나가 시험 전용 모듈의 것인지다(TestOnly — Docs/Design/BuildTargets 3.3절 BD62).
// 읽을 수 없는 꼴의 선언은 오류로 알리고 보통 모듈로 본다. shown은 출력할 경로다.
Result<bool> TextToolCommand::ReadTestOnly(StringView path, StringView shown) noexcept {
    bool existed = false;
    if (auto read = ReadWholeFile(files_, path, ToolMaxSourceBytes, bytes_, existed); !read) {
        // 너무 큰 파일은 ScanFile이 같은 파일을 읽을 때 알린다.
        return read.Error() == ErrorCode::CapacityExceeded
                   ? Result<bool>::Success(false)
                   : Result<bool>::Failure(FailedAt(path, read.Error()).Error());
    }

    if (!existed) {
        return Result<bool>::Success(false);
    }

    const BuildRuleTestOnlyScan scan = ScanBuildRuleTestOnly(
        StringView(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size()));
    if (scan.value == BuildRuleTestOnly::Unreadable) {
        ++scanErrors_;
        if (auto printed =
                Print(CommandletStream::Error,
                      "{}:{}:{}: error: TestOnly must be declared as 'protected override bool "
                      "TestOnly => true;'\n",
                      shown, scan.line, scan.column);
            !printed) {
            return Result<bool>::Failure(printed.Error());
        }
    }

    return Result<bool>::Success(scan.value == BuildRuleTestOnly::True);
}

// 모듈 module의 귀속 파일 하나를 읽어 지금 루트의 메타데이터 모듈 목록에 더하고 꼴 오류를 알린다.
// shown은 출력할 경로(모은 문구의 `file`)다.
Result<void> TextToolCommand::ReadIdsFile(StringView path, StringView shown,
                                          StringView module) noexcept {
    bool existed = false;
    if (auto read = ReadWholeFile(files_, path, ToolMaxSourceBytes, bytes_, existed); !read) {
        if (read.Error() != ErrorCode::CapacityExceeded) {
            return FailedAt(path, read.Error());
        }

        ++metadataErrors_;
        return Print(CommandletStream::Error,
                     "{}: error: the stable id file is larger than {} bytes and is not read\n",
                     shown, ToolMaxSourceBytes);
    }

    // 목록과 읽기 사이에 지워졌으면 귀속 파일이 없는 모듈이다(리플렉션 타입이 없다).
    if (!existed) {
        return Result<void>::Success();
    }

    MetadataGatherModule added;
    if (auto assigned = added.name.TryAssign(module); !assigned) {
        return assigned;
    }

    if (auto assigned = added.idsFile.TryAssign(shown); !assigned) {
        return assigned;
    }

    Array<StableIdFileError> errors(allocator_);
    if (auto read = ReadStableIdTypes(
            StringView(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size()), added.types,
            errors);
        !read) {
        return read;
    }

    for (const StableIdFileError& error : errors) {
        ++metadataErrors_;
        if (auto printed = Print(CommandletStream::Error, "{}:{}:{}: error: {}\n", shown,
                                 error.line, error.column, error.message.View());
            !printed) {
            return printed;
        }
    }

    return metadataModules_[metadataModules_.Size() - 1].TryPushBack(Move(added));
}

// 파일 내용 text의 Format 호출과(헤더면) 상수를 모은다. scan은 같은 text의 문구다.
Result<void> TextToolCommand::ScanFormats(StringView text, StringView shown, usize domain,
                                          const CodeTextScanResult& scan) noexcept {
    bool isHeader = false;
    for (const StringView extension : ToolHeaderExtensions) {
        isHeader = isHeader || shown.EndsWith(extension, StringComparison::CaseSensitive);
    }

    CodeFormatFile file;
    if (auto scanned = ScanCodeFormats(text, scan.texts.View(), isHeader, file.scan); !scanned) {
        return scanned;
    }

    if (file.scan.calls.IsEmpty() && file.scan.constants.IsEmpty()) {
        return Result<void>::Success();
    }

    file.root = roots_.Size() - 1;
    file.domain = domain;
    if (auto assigned = file.path.TryAssign(shown); !assigned) {
        return assigned;
    }

    return formats_.TryPushBack(Move(file));
}

// 소스 파일 하나를 읽어 Loc 문구를 domain에 더하고 lexer 오류를 알린다. shown은 출력할 경로다.
Result<void> TextToolCommand::ScanFile(StringView path, StringView shown, usize domain) noexcept {
    bool existed = false;
    if (auto read = ReadWholeFile(files_, path, ToolMaxSourceBytes, bytes_, existed); !read) {
        if (read.Error() != ErrorCode::CapacityExceeded) {
            return FailedAt(path, read.Error());
        }

        ++scanErrors_;
        return Print(CommandletStream::Error,
                     "{}: error: the source file is larger than {} bytes and is not read\n", shown,
                     ToolMaxSourceBytes);
    }

    CodeTextScanResult scan;
    if (auto scanned = ScanCodeTexts(
            StringView(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size()), scan);
        !scanned) {
        return scanned;
    }

    if (collectFormats_ && !path.EndsWith(ToolBuildRulesSuffix, StringComparison::CaseSensitive)) {
        const StringView text(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size());
        if (auto scanned = ScanFormats(text, shown, domain, scan); !scanned) {
            return scanned;
        }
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
            if (!collectInvariants_) {
                continue;
            }

            TextToolInvariant invariant;
            invariant.line = found.line;
            invariant.column = found.column;
            if (auto assigned = invariant.file.TryAssign(shown); !assigned) {
                return assigned;
            }

            if (auto assigned = invariant.source.TryAssign(found.source.View()); !assigned) {
                return assigned;
            }

            if (auto pushed = invariants_.TryPushBack(Move(invariant)); !pushed) {
                return pushed;
            }

            continue;
        }

        const CodeTextValues values{found.key.View(), found.source.View(), found.note.View(),
                                    found.maxChars};
        if (auto added = AddText(target, values, shown, found.line, found.column); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TextToolCommand::AddText(TextSyncDomain& domain, const CodeTextValues& values,
                                      StringView shown, uint32 line, uint32 column) noexcept {
    TextSyncText text;
    text.maxChars = values.maxChars;
    text.line = line;
    text.column = column;
    if (auto assigned = text.key.TryAssign(values.key); !assigned) {
        return assigned;
    }

    if (auto assigned = text.source.TryAssign(values.source); !assigned) {
        return assigned;
    }

    if (auto assigned = text.note.TryAssign(values.note); !assigned) {
        return assigned;
    }

    if (auto assigned = text.file.TryAssign(shown); !assigned) {
        return assigned;
    }

    if (auto pushed = domain.texts.TryPushBack(Move(text)); !pushed) {
        return pushed;
    }

    ++texts_;
    return Result<void>::Success();
}

Result<void> TextToolCommand::PrintDiagnostic(bool error, StringView file, uint32 line,
                                              uint32 column, StringView message) noexcept {
    return PrintShownDiagnostic(error, Shown(file), line, column, message);
}

Result<void> TextToolCommand::PrintShownDiagnostic(bool error, StringView shown, uint32 line,
                                                   uint32 column, StringView message) noexcept {
    const StringView severity = error ? StringView("error") : StringView("warning");
    if (line == 0) {
        return Print(CommandletStream::Error, "{}: {}: {}\n", shown, severity, message);
    }

    return Print(CommandletStream::Error, "{}:{}:{}: {}: {}\n", shown, line, column, severity,
                 message);
}

Result<void> TextToolCommand::LocalizationFolders(Array<StringView>& out) const noexcept {
    out.Clear();
    for (const TextSyncRoot& root : roots_) {
        if (auto pushed = out.TryPushBack(root.localizationFolder.View()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> TextToolCommand::ListCultures(Array<CultureTag>& out, Array<String>& skipped,
                                           Array<String>& pseudoFolders) noexcept {
    out.Clear();
    skipped.Clear();
    pseudoFolders.Clear();
    for (const TextSyncRoot& root : roots_) {
        Array<String> folders(allocator_);
        bool exists = false;
        if (auto listed =
                ListDirectoryFolders(files_, root.localizationFolder.View(), folders, exists);
            !listed) {
            return FailedAt(root.localizationFolder.View(), listed.Error());
        }

        for (const String& folder : folders) {
            const StringView name = ToolLastName(folder.View());
            auto tag = CultureTag::Parse(name);
            const bool normalized = tag && tag.Value().View() == name;
            if (!normalized || IsPseudoCulture(tag.Value())) {
                String path(allocator_);
                if (auto assigned = path.TryAssign(root.localizationFolder.View()); !assigned) {
                    return assigned;
                }

                if (auto appended = path.TryAppend("/"); !appended) {
                    return appended;
                }

                if (auto appended = path.TryAppend(name); !appended) {
                    return appended;
                }

                Array<String>& list = normalized ? pseudoFolders : skipped;
                if (auto pushed = list.TryPushBack(Move(path)); !pushed) {
                    return pushed;
                }

                continue;
            }

            if (name == SourceCultureFolder) {
                continue;
            }

            bool known = false;
            for (const CultureTag& existing : out) {
                known = known || existing.View() == name;
            }

            if (!known) {
                if (auto pushed = out.TryPushBack(Move(tag.Value())); !pushed) {
                    return pushed;
                }
            }
        }
    }

    algo::Sort(out.View(), [](const CultureTag& left, const CultureTag& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });

    return Result<void>::Success();
}

Result<int32> TextToolCommand::CheckTranslationCulture(StringView option,
                                                       const CultureTag& culture) noexcept {
    StringBuilder<128> reason(allocator_);
    Result<void> built = Result<void>::Success();
    if (culture.View() == SourceCultureFolder) {
        built = reason.TryAppendFormat("{} must not name the source language en", option);
    } else if (IsPseudoCulture(culture)) {
        built = reason.TryAppendFormat(
            "{} must not name the pseudo culture {} (pseudo text is generated from the source "
            "text and has no translation files)",
            option, culture.View());
    } else {
        return Result<int32>::Success(TextToolExitSuccess);
    }

    if (!built) {
        return Result<int32>::Failure(built.Error());
    }

    return Usage(reason.View());
}

Result<int32> TextToolCommand::ResolveDate(String& date) noexcept {
    if (date.View().IsEmpty()) {
        int32 year = 0;
        int32 month = 0;
        int32 day = 0;
        DateTime::UtcNow().GetDate(year, month, day);
        StringBuilder<ToolDateBytes> today(allocator_);
        if (auto formatted = today.TryAppendFormat("{}-{}{}-{}{}", year, month / ToolDecimalRadix,
                                                   month % ToolDecimalRadix, day / ToolDecimalRadix,
                                                   day % ToolDecimalRadix);
            !formatted) {
            return Failed(formatted.Error());
        }

        if (auto assigned = date.TryAssign(today.View()); !assigned) {
            return Failed(assigned.Error());
        }
    }

    if (!IsValidTextSyncDate(date.View())) {
        return Usage("--date must be a calendar date YYYY-MM-DD");
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

Result<void> TextToolCommand::WriteFile(StringView path, StringView bytes,
                                        bool makeFolder) noexcept {
    usize slash = path.ByteCount();
    while (slash > 0 && path.Data()[slash - 1] != ToolPathSeparator) {
        --slash;
    }

    if (slash == 0) {
        platform::Fatal("A text tool file path has no folder");
    }

    const StringView directory = path.SliceBytes(0, slash - 1);
    const StringView name = path.SliceBytes(slash, path.ByteCount() - slash);
    if (makeFolder) {
        if (auto made =
                platform::MakeDirectoryTree(files_, directory.Data(), directory.ByteCount());
            !made) {
            return FailedAt(directory, FileErrorCode(made));
        }
    }

    auto written = WriteFileAtomically(
        files_, allocator_, directory, name,
        Span<const uint8>(reinterpret_cast<const uint8*>(bytes.Data()), bytes.ByteCount()));
    if (!written) {
        return FailedAt(path, written.Error());
    }

    if (!written.Value().notDurable) {
        return Result<void>::Success();
    }

    return PrintDiagnostic(false, path, 0, 0,
                           "the file was replaced, but the folder update could not be confirmed "
                           "as durable");
}

Result<bool> TextToolCommand::FolderExists(StringView path) noexcept {
    bool exists = false;
    if (auto found = files_.DirectoryExists(path.Data(), path.ByteCount(), exists); !found) {
        return Result<bool>::Failure(FailedAt(path, FileErrorCode(found)).Error());
    }

    return Result<bool>::Success(exists);
}

Result<bool> TextToolCommand::FirstDiagnostic(const TextCatalogDiagnostic& diagnostic) noexcept {
    StringBuilder<LineBytes> line(allocator_);
    line.AppendFormat(
        "{}\n{}:{}\n{}\n{}",
        diagnostic.severity == TextCatalogSeverity::Error ? StringView("E") : StringView("W"),
        diagnostic.line, diagnostic.column, diagnostic.file.View(), diagnostic.message.View());
    if (auto built = line.Status(); !built) {
        return Result<bool>::Failure(built.Error());
    }

    const usize position = algo::LowerBound(
        shownDiagnostics_.View(), line.View(), [](const String& shown, StringView wanted) noexcept {
            return StringView::CompareBytes(shown.View(), wanted) < 0;
        });
    if (position < shownDiagnostics_.Size() && shownDiagnostics_[position].View() == line.View()) {
        return Result<bool>::Success(false);
    }

    String kept(allocator_);
    if (auto assigned = kept.TryAssign(line.View()); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    if (auto inserted = shownDiagnostics_.TryInsert(Move(kept), position); !inserted) {
        return Result<bool>::Failure(inserted.Error());
    }

    return Result<bool>::Success(true);
}

StringView TextToolCommand::Shown(StringView path) const noexcept {
    const StringView bases[] = {project_.View(), repository_.View()};
    StringView best = path;
    usize bestBase = 0;
    for (const StringView base : bases) {
        if (base.IsEmpty() || path.ByteCount() <= base.ByteCount() ||
            !path.StartsWith(base, StringComparison::CaseSensitive)) {
            continue;
        }

        // 기준 폴더 이름 중간에서 자르지 않는다(`Root`와 `RootOther`).
        if (!ToolIsSeparator(base.Data()[base.ByteCount() - 1]) &&
            !ToolIsSeparator(path.Data()[base.ByteCount()])) {
            continue;
        }

        if (base.ByteCount() <= bestBase) {
            continue;
        }

        usize start = base.ByteCount();
        while (start < path.ByteCount() && ToolIsSeparator(path.Data()[start])) {
            ++start;
        }

        best = path.SliceBytes(start, path.ByteCount() - start);
        bestBase = base.ByteCount();
    }

    return best;
}

} // namespace rocks
