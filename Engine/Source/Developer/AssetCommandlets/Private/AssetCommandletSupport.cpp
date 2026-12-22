#include <AssetCommandlets/AssetCommandletSupport.h>

#include <Core/Build/BuildInfo.h>
#include <Core/FileError.h>
#include <Core/Text/Path.h>
#include <HostConfig/HostSettings.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Platform/Thread.h>
#include <Projects/EnabledPluginSet.h>
#include <Projects/PluginCatalog.h>
#include <Projects/PluginResolveContext.h>
#include <Projects/ProjectDescriptor.h>
#include <Projects/ProjectLocation.h>

// 에셋 명령의 공용 도구 구현이다(Docs/Design/AssetSystem 13절).
namespace rocks::commandlet_host {
namespace {

// 할당 실패는 진단 줄로 바꾸지 않고 함수 오류로 돌려준다(호스트가 쓴다 — 다른 명령과 같다,
// 14.1.119 할당 실패 전수가 찾음). 참이면 failure를 채웠다.
bool FailOnOutOfMemory(ErrorCode error, Result<int32>& failure) noexcept {
    if (error != ErrorCode::OutOfMemory) {
        return false;
    }

    failure = Result<int32>::Failure(error);
    return true;
}

// names에 name이 있는지다(대소문자 구분 — 로더 표 이름).
bool ContainsModuleName(const Array<StringView>& names, StringView name) noexcept {
    for (const StringView candidate : names) {
        if (candidate == name) {
            return true;
        }
    }

    return false;
}

// 프로젝트 플러그인 해석 문맥이다(Launch ProjectPluginContext와 같다 — 에셋 명령은 에디터 자료를
// 읽는 도구라 Editor 타깃, 호스트 플랫폼, 이 빌드의 구성).
constexpr PluginResolveContext AssetPluginContext{
    .targetType = DescriptorTargetType::Editor,
    .platform = ROCKS_PLATFORM_WINDOWS ? DescriptorPlatform::Windows : DescriptorPlatform::MacOS,
    .configuration = ROCKS_BUILD_DEBUG         ? DescriptorConfiguration::Debug
                     : ROCKS_BUILD_DEVELOPMENT ? DescriptorConfiguration::Development
                                               : DescriptorConfiguration::Release};
// Editor 타깃 이름 끝(`<프로젝트>Editor` — Launch와 같다)과 플러그인 폴더 이름이다.
constexpr StringView AssetPluginTargetSuffix = "Editor";
constexpr StringView AssetPluginsFolder = "/Plugins";

// 프로젝트가 켠 플러그인의 Runtime 모듈 이름을 session.pluginModules에
// 모은다(Docs/Design/UiToolkit/ 53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.5절 6항 b — UE
// commandlet이 프로젝트가 켠 플러그인 모듈을 올리는 것과 같다). 기술자·플러그인 해석 실패는 `<오류
// 코드>: <경로>: <이유>` 줄이다. 거짓이면 failure를 채웠다.
bool CollectProjectPluginModules(CommandletOutput& output, Allocator& allocator, StringView command,
                                 EditSession& session, Result<int32>& failure) noexcept {
    String directory(allocator);
    String name(allocator);
    if (auto found = FindProjectFrom(session.layout.Root(), directory, name); !found) {
        if (!FailOnOutOfMemory(found.Error(), failure)) {
            failure = Fail(output, allocator, command, 1, "{}: {}: cannot find the project file",
                           ErrorCodeName(found.Error()), session.layout.Root());
        }

        return false;
    }

    String descriptorPath(allocator);
    String target(allocator);
    String projectPlugins(allocator);
    String enginePlugins(allocator);
    const StringView engine = session.layout.EngineDirectory();
    if (!descriptorPath.TryAppend(directory.View()) || !descriptorPath.TryAppend("/") ||
        !descriptorPath.TryAppend(name.View()) ||
        !descriptorPath.TryAppend(ProjectDescriptorExtension) || !target.TryAppend(name.View()) ||
        !target.TryAppend(AssetPluginTargetSuffix) || !projectPlugins.TryAppend(directory.View()) ||
        !projectPlugins.TryAppend(AssetPluginsFolder) ||
        (!engine.IsEmpty() &&
         (!enginePlugins.TryAppend(engine) || !enginePlugins.TryAppend(AssetPluginsFolder)))) {
        failure = Result<int32>::Failure(ErrorCode::OutOfMemory);
        return false;
    }

    ProjectDescriptor descriptor;
    if (auto read = descriptor.TryRead(descriptorPath.View()); !read) {
        if (!FailOnOutOfMemory(read.Error(), failure)) {
            failure = Fail(output, allocator, command, 1, "{}: {}: {}", ErrorCodeName(read.Error()),
                           descriptorPath.View(), descriptor.ErrorText());
        }

        return false;
    }

    // 엔진 디렉터리가 없는 구성(단위 시험)은 프로젝트 플러그인만 찾는다.
    const StringView engineRoots[] = {enginePlugins.View()};
    const Span<const StringView> roots =
        engine.IsEmpty() ? Span<const StringView>() : Span<const StringView>(engineRoots);
    PluginCatalog catalog;
    if (auto discovered = catalog.TryDiscover(roots, projectPlugins.View()); !discovered) {
        if (!FailOnOutOfMemory(discovered.Error(), failure)) {
            failure =
                Fail(output, allocator, command, 1, "{}: {}: {}", ErrorCodeName(discovered.Error()),
                     directory.View(), catalog.ErrorText());
        }

        return false;
    }

    EnabledPluginSet enabled;
    if (auto resolved = enabled.TryResolve(AssetPluginContext, target.View(),
                                           Span<const PluginReference>(), descriptor, catalog);
        !resolved) {
        if (!FailOnOutOfMemory(resolved.Error(), failure)) {
            failure = Fail(output, allocator, command, 1, "{}: {}: {}",
                           ErrorCodeName(resolved.Error()), directory.View(), enabled.ErrorText());
        }

        return false;
    }

    for (usize index = 0; index < enabled.Count(); ++index) {
        const PluginDescriptor& plugin = enabled.At(index);
        for (usize module = 0; module < plugin.ModuleCount(); ++module) {
            const ModuleDescriptor& entry = plugin.Module(module);
            if (entry.type != DescriptorModuleType::Runtime ||
                !EnabledPluginSet::IncludesModule(entry, AssetPluginContext)) {
                continue;
            }

            String copied(allocator);
            if (!copied.TryAppend(entry.name) ||
                !session.pluginModuleNames.TryPushBack(Move(copied))) {
                failure = Result<int32>::Failure(ErrorCode::OutOfMemory);
                return false;
            }
        }
    }

    // 이름 배열이 다 찬 뒤 view를 만든다(배열이 자라면 String이 옮겨진다).
    for (const String& moduleName : session.pluginModuleNames) {
        if (!session.pluginModules.TryPushBack(moduleName.View())) {
            failure = Result<int32>::Failure(ErrorCode::OutOfMemory);
            return false;
        }
    }

    session.types.SetExtraModules(
        Span<const StringView>(session.pluginModules.Data(), session.pluginModules.Size()));
    return true;
}

} // namespace

bool OpenProject(CommandletOutput& output, Allocator& allocator, StringView command,
                 StringView project, StringView engineDirectory, ProjectLayout& layout,
                 Result<int32>& failure, AssetSessionScope scope) noexcept {
    String directory(allocator);
    String name(allocator);
    const bool engineOnly = scope == AssetSessionScope::EngineOnly;
    if (engineOnly) {
        project = StringView();
    } else if (project.IsEmpty()) {
        // 현재 디렉터리를 절대 경로로 만든 뒤(layout이 작업 디렉터리 기준으로 푼다) 위로 찾는다.
        ProjectLayout working(allocator);
        if (auto initialized = working.Initialize(".", StringView()); !initialized) {
            if (!FailOnOutOfMemory(initialized.Error(), failure)) {
                failure =
                    Fail(output, allocator, command, 1, "cannot resolve the current directory ({})",
                         ErrorCodeName(initialized.Error()));
            }

            return false;
        }

        if (auto found = FindProjectFrom(working.Root(), directory, name); !found) {
            if (FailOnOutOfMemory(found.Error(), failure)) {
                return false;
            }

            failure =
                found.Error() == ErrorCode::NotFound
                    ? Fail(output, allocator, command, 1,
                           "no project found: no '*.rocksproject' in '{}' or above; use "
                           "--project=<dir>",
                           working.Root())
                    : Fail(output, allocator, command, 1, "cannot search for the project ({})",
                           ErrorCodeName(found.Error()));
            return false;
        }

        project = directory.View();
    }

    // 엔진 디렉터리(4.7절 1)다.
    Array<char> engineStorage(allocator);
    StringView engine = engineDirectory;
    if (engine.IsEmpty()) {
        if (auto sized = engineStorage.TryResize(MaxNativePathBytes() + 1); !sized) {
            failure = Result<int32>::Failure(sized.Error());
            return false;
        }

        auto found = FindEngineDirectory(Span<char>(engineStorage.Data(), engineStorage.Size()));
        if (!found) {
            if (!FailOnOutOfMemory(found.Error(), failure)) {
                failure = Fail(output, allocator, command, 1,
                               "{}: Engine/Config: cannot find the engine (use --engine-dir=<dir>)",
                               ErrorCodeName(found.Error()));
            }

            return false;
        }

        engine = StringView(engineStorage.Data(), found.Value());
    }

    if (auto initialized = layout.Initialize(project, engine); !initialized) {
        if (!FailOnOutOfMemory(initialized.Error(), failure)) {
            failure =
                Fail(output, allocator, command, 1, "'{}' is not a usable project directory ({})",
                     engineOnly ? engine : project, ErrorCodeName(initialized.Error()));
        }

        return false;
    }

    // 엔진 전용 배치에는 프로젝트 기술자가 없다.
    if (engineOnly) {
        return true;
    }

    // --project로 준 디렉터리에도 프로젝트 기술자가 있어야 한다(오타로 빈 색인을 내지 않게).
    String descriptorDirectory(allocator);
    auto found = FindProjectFrom(layout.Root(), descriptorDirectory, name);
    if (!found && found.Error() != ErrorCode::NotFound) {
        if (!FailOnOutOfMemory(found.Error(), failure)) {
            failure = Fail(output, allocator, command, 1, "cannot search for the project ({})",
                           ErrorCodeName(found.Error()));
        }

        return false;
    }

    if (!found || descriptorDirectory.View() != layout.Root()) {
        failure = Fail(output, allocator, command, 1, "no '*.rocksproject' in '{}'", layout.Root());
        return false;
    }

    return true;
}

PackageReadOptions IndexReadOptions() noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    // 이 엔진보다 새 엔진이 저장한 패키지는 NewerVersion이다(UE AssetRegistry도 읽지 않는다).
    options.engineVersion = build::CurrentEngineVersion();
    return options;
}

ScanScheduler::ScanScheduler(Allocator& allocator) noexcept : scheduler_(allocator) {
    const uint32 processors = platform::LogicalProcessorCount();
    const uint32 helpers = processors > 1 ? processors - 1 : 0;
    WorkerSchedulerConfig config;
    config.workerCount = helpers < CommandletScanWorkers ? helpers : CommandletScanWorkers;
    started_ = config.workerCount != 0 && static_cast<bool>(scheduler_.Start(config));
}

ScanScheduler::~ScanScheduler() noexcept {
    if (started_) {
        (void)scheduler_.Shutdown();
    }
}

CookWorkScheduler::CookWorkScheduler(Allocator& allocator) noexcept : scheduler_(allocator) {
    const uint32 processors = platform::LogicalProcessorCount();
    const uint32 helpers = processors > 1 ? processors - 1 : 0;
    WorkerSchedulerConfig config;
    config.workerCount = helpers < CommandletCookWorkersMax ? helpers : CommandletCookWorkersMax;
    started_ = config.workerCount != 0 && static_cast<bool>(scheduler_.Start(config));
}

CookWorkScheduler::~CookWorkScheduler() noexcept {
    if (started_) {
        (void)scheduler_.Shutdown();
    }
}

StringView AssetTextDiagnosticName(reflection_text::TextDiagnosticCode code) noexcept {
    return code == reflection_text::TextDiagnosticCode::HiddenEnumerator
               ? StringView(AssetDiagnosticName(AssetDiagnosticCode::InvalidSetting))
               : reflection_text::TextDiagnosticCodeName(code);
}

Result<String> AbsoluteCommandPath(Allocator& allocator, StringView path,
                                   bool* workingFailed) noexcept {
    if (workingFailed != nullptr) {
        *workingFailed = false;
    }

    auto kind = Path::Root(path);
    if (!kind || kind.Value() != PathRoot::Relative) {
        String copy(allocator);
        if (auto assigned = copy.TryAssign(path); !assigned) {
            return Result<String>::Failure(assigned.Error());
        }

        return Result<String>::Success(rocks::Move(copy));
    }

    Array<char> working(allocator);
    if (auto sized = working.TryResize(MaxNativePathBytes() + 1); !sized) {
        return Result<String>::Failure(sized.Error());
    }

    usize bytes = 0;
    if (auto got = platform::GetStandardDirectory(platform::StandardDirectory::Working,
                                                  working.Data(), working.Size(), bytes);
        !got) {
        if (workingFailed != nullptr) {
            *workingFailed = true;
        }

        return Result<String>::Failure(FileErrorCode(got));
    }

    return Path::MakeAbsolute(allocator, StringView(working.Data(), bytes), path);
}

bool ParseWaitMilliseconds(StringView text, uint32& out) noexcept {
    uint32 seconds = 0;
    for (char digit : text) {
        if (digit < '0' || digit > '9') {
            return false;
        }

        seconds = seconds * 10 + static_cast<uint32>(digit - '0');
        if (seconds > MaxWaitSeconds) {
            return false;
        }
    }

    out = seconds * MillisecondsPerSecond;
    return true;
}

uint32 RemainingWaitMilliseconds(uint32 waitMilliseconds, uint64 startNanoseconds,
                                 uint64 nowNanoseconds) noexcept {
    constexpr uint64 NanosecondsPerMillisecond = 1000000;
    const uint64 elapsed = nowNanoseconds > startNanoseconds
                               ? (nowNanoseconds - startNanoseconds) / NanosecondsPerMillisecond
                               : 0;
    return elapsed >= waitMilliseconds ? 0u : static_cast<uint32>(waitMilliseconds - elapsed);
}

bool OpenSession(CommandletOutput& output, Allocator& allocator, StringView command,
                 StringView project, StringView engineDirectory, StringView wait, bool write,
                 EditSession& session, Result<int32>& failure, AssetSessionScope scope) noexcept {
    if (!OpenProject(output, allocator, command, project, engineDirectory, session.layout, failure,
                     scope)) {
        return false;
    }

    // 쓰기 명령은 색인을 만들기 전에 잠근다(7·8절 — 쓰기 판정은 잠금 아래에서 본 디스크로 한다).
    if (write) {
        uint32 milliseconds = 0;
        (void)ParseWaitMilliseconds(wait, milliseconds);
        if (auto held = session.lock.Acquire(session.layout, milliseconds); !held) {
            const StringView what = scope == AssetSessionScope::EngineOnly ? StringView("engine")
                                                                           : StringView("project");
            failure = held.Error() == ErrorCode::Busy
                          ? Fail(output, allocator, command, 1,
                                 "Busy: {}: the {} is locked by another process; use "
                                 "--wait=<seconds>",
                                 session.layout.Root(), what)
                          : Fail(output, allocator, command, 1, "{}: {}: cannot lock the {}",
                                 ErrorCodeName(held.Error()), session.layout.Root(), what);
            return false;
        }
    }

    if (scope != AssetSessionScope::EngineOnly &&
        !CollectProjectPluginModules(output, allocator, command, session, failure)) {
        return false;
    }

    if (auto started = session.types.Start(); !started) {
        // 프로젝트가 켠 플러그인 모듈이 이 실행 파일에 없다(타깃이 그 플러그인을 참조하지 않았다).
        const bool pluginMissing =
            started.Error() == ErrorCode::NotFound &&
            ContainsModuleName(session.pluginModules, session.types.Module());
        failure =
            started.Error() == ErrorCode::OutOfMemory ? Result<int32>::Failure(started.Error())
            : pluginMissing
                ? Fail(output, allocator, command, 1,
                       "NotFound: {}: plugin module is not linked into this host",
                       session.types.Module())
                : Fail(output, allocator, command, 1, "{}: {}: cannot register the asset types",
                       ErrorCodeName(started.Error()), session.types.Module());
        return false;
    }

    const AssetTypeHookSetup& hookSetup = session.context->typeHooks;
    if (hookSetup.registerHooks != nullptr) {
        if (auto registered =
                hookSetup.registerHooks(hookSetup.state, session.hooks, session.hookTokens);
            !registered) {
            failure = registered.Error() == ErrorCode::OutOfMemory
                          ? Result<int32>::Failure(registered.Error())
                          : Fail(output, allocator, command, 1,
                                 "{}: cannot register the asset type hooks",
                                 ErrorCodeName(registered.Error()));
            return false;
        }
    }

    const AssetImporterSetup& setup = session.context->importers;
    if (setup.registerImporters != nullptr) {
        if (auto registered =
                setup.registerImporters(setup.state, session.importers, session.importerTokens);
            !registered) {
            failure = registered.Error() == ErrorCode::OutOfMemory
                          ? Result<int32>::Failure(registered.Error())
                          : Fail(output, allocator, command, 1, "{}: cannot register the importers",
                                 ErrorCodeName(registered.Error()));
            return false;
        }
    }

    AssetServiceConfig config;
    config.importers = &session.importers;
    config.packages.types = &session.types.Types();
    config.packages.files = &platform::PhysicalFileSystem();
    config.packages.hooks = &session.hooks;
    config.packages.read = IndexReadOptions();
    config.packages.registryContext = CommandletAssetContext;
    config.packages.registryOptions.names = &session.types.Names();
    config.cacheFiles = &platform::PhysicalFileSystem();
    config.scheduler = session.scan.Get();
    auto made = UniquePtr<AssetService>::TryMake(allocator, allocator, session.layout, config);
    if (!made) {
        failure = Result<int32>::Failure(made.Error());
        return false;
    }

    session.service = Move(made.Value());
    if (auto initialized = session.service->Initialize(); !initialized) {
        failure =
            initialized.Error() == ErrorCode::OutOfMemory
                ? Result<int32>::Failure(initialized.Error())
                : Fail(output, allocator, command, 1, "{}: {}: cannot scan the content directory",
                       ErrorCodeName(initialized.Error()), session.layout.Root());
        return false;
    }

    return true;
}

namespace {

// 편집 경고 이름이다(EditorWarningKind 순서).
const char* WarningName(EditorWarningKind kind) noexcept {
    constexpr const char* Names[] = {"ExcludedDependency",
                                     "UnresolvedImport",
                                     "DroppedUnresolvedImport",
                                     "NotDurable",
                                     "OrphanNotDeleted",
                                     "AliasResolved",
                                     "AliasTableUnreadable",
                                     "AliasNotRestored",
                                     "AliasRemoved",
                                     "ImportRecordDropped",
                                     "ImportWarning",
                                     "OrphanedOutput",
                                     "ClassDefaultsChanged",
                                     "ClassDefaultsUnavailable",
                                     "SourceRebuildWarning",
                                     "DroppedEventBindings",
                                     "UnresolvedEventBindings",
                                     "DuplicateWarning"};
    static_assert(sizeof(Names) / sizeof(Names[0]) ==
                      static_cast<usize>(EditorWarningKind::DuplicateWarning) + 1,
                  "every editor warning needs a name");
    return Names[static_cast<usize>(kind)];
}

// 진단 코드 이름이다(None이면 원본 오류 이름).
const char* DiagnosticName(const AssetDiagnostic& diagnostic, ErrorCode error) noexcept {
    return diagnostic.code != AssetDiagnosticCode::None ? AssetDiagnosticName(diagnostic.code)
                                                        : ErrorCodeName(error);
}

} // namespace

Result<int32> WriteWarnings(CommandletOutput& output, Allocator& allocator, StringView command,
                            const Array<EditorWarning>& warnings) noexcept {
    for (const EditorWarning& warning : warnings) {
        const AssetDiagnostic& diagnostic = warning.diagnostic;
        // 별칭으로 푼 경로는 옛 경로(경고에 담긴 텍스트)와 대상을 쓴다.
        if (warning.kind == EditorWarningKind::AliasResolved) {
            auto written = Fail(output, allocator, command, 0,
                                "AliasResolved: {}: warning resolved through an alias to {}",
                                warning.Text(), diagnostic.asset);
            if (!written) {
                return written;
            }

            continue;
        }

        // 삭제가 지운 별칭은 그 별칭 경로와 대상을 쓴다.
        if (warning.kind == EditorWarningKind::AliasRemoved) {
            auto written = Fail(output, allocator, command, 0,
                                "AliasRemoved: {}: warning removed the alias to {}", warning.Text(),
                                diagnostic.asset);
            if (!written) {
                return written;
            }

            continue;
        }

        auto written = Fail(output, allocator, command, 0, "{}: {}: warning {} (related {})",
                            DiagnosticName(diagnostic, diagnostic.error), diagnostic.asset,
                            WarningName(warning.kind), diagnostic.related);
        if (!written) {
            return written;
        }
    }

    return Result<int32>::Success(0);
}

Result<int32> WriteFailure(CommandletOutput& output, Allocator& allocator, StringView command,
                           StringView target, const reflection_text::TextDiagnostics& diagnostics,
                           const AssetDiagnostic& failure, ErrorCode error) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<int32>::Failure(error);
    }

    for (usize index = 0; index < diagnostics.Count(); ++index) {
        const auto entry = diagnostics.Get(index);
        auto written = Fail(output, allocator, command, 1, "{}: {}: {}",
                            AssetTextDiagnosticName(entry.code), entry.path, entry.message);
        if (!written) {
            return written;
        }
    }

    if (diagnostics.Count() != 0) {
        return Result<int32>::Success(1);
    }

    if (error == ErrorCode::Unsupported && failure.code == AssetDiagnosticCode::None) {
        return Fail(output, allocator, command, 1,
                    "Unsupported: {}: a value cannot be written as lines; use --json", target);
    }

    // 설명: 진단 코드가 있으면 원본 오류 이름, 없으면(코드 자리에 이미 원본 오류) "failed". 관련
    // 대상이 있으면 붙인다(MissingDependency의 대상 등).
    const char* description =
        failure.code != AssetDiagnosticCode::None ? ErrorCodeName(error) : "failed";
    if (!failure.related.IsNull()) {
        return Fail(output, allocator, command, 1, "{}: {}: {} (related {})",
                    DiagnosticName(failure, error), target, description, failure.related);
    }

    return Fail(output, allocator, command, 1, "{}: {}: {}", DiagnosticName(failure, error), target,
                description);
}

Result<int32> FlushCache(CommandletOutput& output, Allocator& allocator, StringView command,
                         EditSession& session) noexcept {
    auto flushed = session.service->FlushCache(session.lock);
    if (flushed) {
        return Result<int32>::Success(0);
    }

    if (flushed.Error() == ErrorCode::OutOfMemory) {
        return Result<int32>::Failure(flushed.Error());
    }

    return Fail(output, allocator, command, 0, "{}: {}: warning CacheNotWritten",
                ErrorCodeName(flushed.Error()), session.layout.IntermediateDirectory());
}

} // namespace rocks::commandlet_host
