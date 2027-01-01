#include <AssetCommandlets/AssetCommandletSupport.h>

#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetTypeHookSetRegistry.h>
#include <AssetDatabase/ProjectPluginMounts.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Build/BuildInfo.h>
#include <Core/FileError.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Path.h>
#include <HostConfig/HostSettings.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Platform/Thread.h>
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

bool StartModule(CommandletOutput& output, Allocator& allocator, StringView command,
                 const EditSession& session, StringView module, Result<int32>& failure) noexcept {
    const ModuleLoadReport loaded = session.context->modules->Load(module);
    if (loaded.IsOk()) {
        return true;
    }

    const ErrorCode error = loaded.error != ErrorCode::None ? loaded.error : ErrorCode::Unsupported;
    if (!FailOnOutOfMemory(error, failure)) {
        failure = Fail(output, allocator, command, 1, "{}: {}: cannot start the module",
                       ErrorCodeName(error), module);
    }

    return false;
}

// 플러그인이 올린 임포터를 세션에 등록한다(Docs/Design/BuildTargets 3.15절 BD68): 프로젝트가 켠
// 것은 임포터 표에, 끈 것은 disabledImporters에. 엔진만 여는 세션은 프로젝트가 없으므로 모두 표에
// 넣는다. 까닭은 등록부가 Error로 남긴다.
Result<void> RegisterPluginImporters(EditSession& session) noexcept {
    const auto* sets = session.context->modules->Services().Find<AssetImporterSetRegistry>();
    if (sets == nullptr) {
        return Result<void>::Success();
    }

    const ProjectPluginSet* plugins = session.plugins.Plugins();
    return plugins != nullptr
               ? sets->RegisterEnabled(*plugins, session.importers, session.importerTokens,
                                       session.disabledImporters)
               : sets->RegisterAll(session.importers, session.importerTokens);
}

} // namespace

bool CollectPluginModules(CommandletOutput& output, Allocator& allocator, StringView command,
                          const ProjectLayout& layout, const ModuleLoader& modules,
                          ProjectPluginModules& plugins, Result<int32>& failure,
                          PluginModuleScope scope) noexcept {
    if (auto collected = plugins.Collect(layout, modules, scope); !collected) {
        if (!FailOnOutOfMemory(collected.Error(), failure)) {
            failure = Fail(output, allocator, command, 1, "{}: {}",
                           ErrorCodeName(collected.Error()), plugins.ErrorText());
        }

        return false;
    }

    for (const StringView name : plugins.NotLinked()) {
        // 종료 코드를 바꾸지 않는 줄이다(쓰기 실패만 명령 오류).
        auto warned = Fail(output, allocator, command, 0,
                           "warning: {}: plugin module is not linked into this host; its asset "
                           "types are not available",
                           name);
        if (!warned) {
            failure = Move(warned);
            return false;
        }
    }

    for (const StringView name : plugins.NotLinkedTools()) {
        auto noted = Fail(output, allocator, command, 0,
                          "note: {}: plugin tool module is not linked into this host; its cook "
                          "processors and asset hooks are not available",
                          name);
        if (!noted) {
            failure = Move(noted);
            return false;
        }
    }

    return true;
}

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

    // 켜진 플러그인의 콘텐츠를 마운트한다(4.8절 1).
    String pluginError(allocator);
    if (auto mounted = MountProjectPlugins(layout, pluginError); !mounted) {
        if (!FailOnOutOfMemory(mounted.Error(), failure)) {
            failure = Fail(output, allocator, command, 1, "{}: {}", ErrorCodeName(mounted.Error()),
                           pluginError.View());
        }

        return false;
    }

    return true;
}

bool FindMountOption(CommandletOutput& output, Allocator& allocator, StringView command,
                     const ProjectLayout& layout, StringView name, AssetMount& mount,
                     Result<int32>& failure) noexcept {
    String path(allocator);
    if (!path.TryAppend("/") || !path.TryAppend(name)) {
        failure = Result<int32>::Failure(ErrorCode::OutOfMemory);
        return false;
    }

    auto parsed = layout.ParseMount(path.View());
    if (!parsed) {
        failure = Result<int32>::Failure(parsed.Error());
        return false;
    }

    if (parsed.Value() != AssetMount::None) {
        mount = parsed.Value();
        return true;
    }

    String names(allocator);
    for (usize index = 0; index < layout.MountCount(); ++index) {
        const AssetMount existing = AssetMountAt(index);
        if (!layout.HasMount(existing)) {
            continue;
        }

        // 마운트 표기의 앞 '/'는 뗀다.
        const StringView full = layout.MountName(existing);
        if ((!names.IsEmpty() && !names.TryAppend(", ")) ||
            !names.TryAppend(full.SliceBytes(1, full.ByteCount() - 1))) {
            failure = Result<int32>::Failure(ErrorCode::OutOfMemory);
            return false;
        }
    }

    failure = Fail(output, allocator, command, 2, "--mount={}: no such content mount (mounts: {})",
                   name, names.View());
    return false;
}

PackageReadOptions IndexReadOptions() noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    // 이 엔진보다 새 엔진이 저장한 패키지는 NewerVersion이다(UE AssetRegistry도 읽지 않는다).
    options.engineVersion = build::CurrentEngineVersion();
    return options;
}

namespace {

// scheduler를 min(논리 프로세서 − 1, count, limit)개 worker로 시작한다. 0개이거나 시작하지 못하면
// 거짓이다.
bool StartWorkers(WorkerScheduler& scheduler, uint32 count, uint32 limit) noexcept {
    const uint32 processors = platform::LogicalProcessorCount();
    WorkerSchedulerConfig config;
    config.workerCount = math::Min(processors > 1 ? processors - 1 : 0, math::Min(count, limit));
    return config.workerCount != 0 && static_cast<bool>(scheduler.Start(config));
}

} // namespace

ScanScheduler::ScanScheduler(Allocator& allocator, uint32 workerLimit) noexcept
    : scheduler_(allocator) {
    started_ = StartWorkers(scheduler_, CommandletScanWorkers, workerLimit);
}

ScanScheduler::~ScanScheduler() noexcept {
    if (started_) {
        (void)scheduler_.Shutdown();
    }
}

CookWorkScheduler::CookWorkScheduler(Allocator& allocator, uint32 workerLimit) noexcept
    : scheduler_(allocator) {
    started_ = StartWorkers(scheduler_, CommandletCookWorkersMax, workerLimit);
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

    if (scope != AssetSessionScope::EngineOnly) {
        if (!CollectPluginModules(output, allocator, command, session.layout,
                                  *session.context->modules, session.plugins, failure,
                                  PluginModuleScope::RuntimeAndDeveloper)) {
            return false;
        }

        session.types.SetExtraModules(session.plugins.Linked());
    }

    if (auto started = session.types.Start(); !started) {
        failure =
            started.Error() == ErrorCode::OutOfMemory
                ? Result<int32>::Failure(started.Error())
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

    // 플러그인의 hook이다(Docs/Design/BuildTargets 3.13절). 까닭은 등록부가 Error로 남긴다.
    if (auto registered =
            RegisterPluginTypeHooks(*session.context->modules, session.hooks, session.hookTokens);
        !registered) {
        failure = registered.Error() == ErrorCode::OutOfMemory
                      ? Result<int32>::Failure(registered.Error())
                      : Fail(output, allocator, command, 1,
                             "{}: cannot register the asset type hooks of the plugins",
                             ErrorCodeName(registered.Error()));
        return false;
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

    if (auto registered = RegisterPluginImporters(session); !registered) {
        failure = registered.Error() == ErrorCode::OutOfMemory
                      ? Result<int32>::Failure(registered.Error())
                      : Fail(output, allocator, command, 1,
                             "{}: cannot register the importers of the plugins",
                             ErrorCodeName(registered.Error()));
        return false;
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

bool ResolveAssetArgument(CommandletOutput& output, Allocator& allocator, StringView command,
                          const EditSession& session, StringView argument, AssetId& id,
                          Result<int32>& failure) noexcept {
    if (!argument.StartsWith("/", StringComparison::CaseSensitive)) {
        auto parsed = AssetId::TryParse(argument);
        if (!parsed || parsed.Value().IsNull()) {
            failure = Fail(output, allocator, command, 1, "InvalidPath: {}: not a path or AssetId",
                           argument);
            return false;
        }

        id = parsed.Value();
        return true;
    }

    auto path = session.layout.ParsePath(argument);
    if (!path) {
        failure =
            path.Error() == ErrorCode::OutOfMemory
                ? Result<int32>::Failure(path.Error())
                : Fail(output, allocator, command, 1, "InvalidPath: {}: not a path", argument);
        return false;
    }

    // 옮기거나 이름을 바꾼 에셋의 옛 경로는 별칭으로 풀고 경고 줄을 쓴다(AssetSystem 7.1-17 A2e1).
    Array<EditorWarning> warnings(allocator);
    AssetDiagnostic aliasTable;
    auto entry = session.service->FindEntry(path.Value(), &warnings, &aliasTable);
    if (!entry && entry.Error() == ErrorCode::OutOfMemory) {
        failure = Result<int32>::Failure(entry.Error());
        return false;
    }

    if (auto warned = WriteWarnings(output, allocator, command, warnings); !warned) {
        failure = Move(warned);
        return false;
    }

    if (!entry) {
        failure = aliasTable.code != AssetDiagnosticCode::None
                      ? Fail(output, allocator, command, 1, "{}: {}: the alias table is unreadable",
                             AssetDiagnosticName(aliasTable.code), argument)
                      : Fail(output, allocator, command, 1, "{}: {}: no package",
                             ErrorCodeName(entry.Error()), argument);
        return false;
    }

    id = entry.Value()->id;
    return true;
}

bool StartLevelTypeModules(CommandletOutput& output, Allocator& allocator, StringView command,
                           const EditSession& session, StringView commandModule,
                           Result<int32>& failure) noexcept {
    if (!StartModule(output, allocator, command, session, commandModule, failure)) {
        return false;
    }

    for (const StringView module : LevelTypeModules) {
        if (!StartModule(output, allocator, command, session, module, failure)) {
            return false;
        }
    }

    return true;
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
