#include "BakeLightingRun.h"

#include "BakeLightingReport.h"

#include <AssetCommandlets/ProjectEngineSettings.h>
#include <AssetDatabase/LogicalPath.h>
#include <Config/ConfigContext.h>
#include <MaterialCook/MaterialCookFormats.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Platform/Thread.h>
#include <StaticLightingTypes/StaticLightingSettings.generated.h>
#include <StaticLightingTypes/StaticLightingSettings.h>
#include <World/WorldClassesSettings.generated.h>
#include <World/WorldClassesSettings.h>
#include <World/WorldSettingsClassResolve.h>

namespace rocks::commandlet_host {

namespace BakeLightingRun_cpp {

namespace {

// 레벨에 놓을 수 있는 타입의 모듈이다. 여기와 AssetTypeModules의 의존에 없는 타입이 레벨에 있으면
// 그 레벨은 굽지 않는다(OpenLevel의 readOnly).
constexpr StringView LevelTypeModules[] = {"Ignis", "Ai", "ScriptWorld"};
// 세션을 부르는 간격이다. 한 번에 atlas 하나나 Level 하나를 저장하므로 저장에 비해 짧다.
constexpr uint32 UpdateIntervalMilliseconds = 5;
constexpr ContextId BakeWorldContext{0x42414b454c49544eull, 1};

int32 ExitCodeOf(LightBakeResult result) noexcept {
    switch (result) {
    case LightBakeResult::Succeeded:
    case LightBakeResult::UpToDate:
        return 0;
    case LightBakeResult::Cancelled:
        return CommandletCancelledExitCode;
    case LightBakeResult::Blocked:
        return BakeLightingCheckFailed;
    case LightBakeResult::ComputeFailed:
        return BakeLightingComputeFailed;
    case LightBakeResult::PublishFailed:
        return BakeLightingPublishFailed;
    }

    return BakeLightingCheckFailed;
}

// 등록하지 않은 설정이면 null이다.
template <class T>
const T* FindSettings(const config::ConfigContext* context) noexcept {
    return context == nullptr
               ? nullptr
               : static_cast<const T*>(context->FindSettings(GeneratedType<T>::Id()));
}

} // namespace

} // namespace BakeLightingRun_cpp

BakeLightingRun::BakeLightingRun(const BakeLightingCommandContext& command, EditSession& session,
                                 const BakeLightingArguments& arguments,
                                 CommandletOutput& output) noexcept
    : command_(command), session_(session), arguments_(arguments), output_(output),
      allocator_(*command.assets->allocator), outputDirectory_(allocator_), profile_(allocator_),
      formats_(allocator_), nuggets_(allocator_, platform::PhysicalFileSystem()),
      scheduler_(allocator_), world_(allocator_), buildLevels_(allocator_) {
}

Result<int32> BakeLightingRun::Run() noexcept {
    using Step = Result<int32> (BakeLightingRun::*)() noexcept;
    constexpr Step Steps[] = {&BakeLightingRun::LoadTypes, &BakeLightingRun::ReadProjectSettings,
                              &BakeLightingRun::ReadProfile, &BakeLightingRun::OpenLevels};
    for (const Step step : Steps) {
        auto code = (this->*step)();
        if (!code || code.Value() != ContinueCommand) {
            return code;
        }
    }

    auto baked = Bake();
    if (!baked || !arguments_.outputDirectory.IsEmpty()) {
        return baked;
    }

    auto flushed = FlushCache(output_, allocator_, BakeLightingName, session_);
    return flushed ? Move(baked) : Move(flushed);
}

Result<int32> BakeLightingRun::Refuse(ErrorCode error, StringView target, StringView text,
                                      int32 code) noexcept {
    return error == ErrorCode::OutOfMemory ? Result<int32>::Failure(error)
                                           : Fail(output_, allocator_, BakeLightingName, code,
                                                  "{}: {}: {}", ErrorCodeName(error), target, text);
}

Result<int32> BakeLightingRun::LoadTypes() noexcept {
    using namespace BakeLightingRun_cpp;
    for (const StringView module : LevelTypeModules) {
        const ModuleLoadReport loaded = command_.assets->modules->Load(module);
        if (!loaded.IsOk()) {
            return Refuse(loaded.error != ErrorCode::None ? loaded.error : ErrorCode::Unsupported,
                          module, "cannot start the module");
        }
    }

    return Result<int32>::Success(ContinueCommand);
}

Result<int32> BakeLightingRun::ReadProjectSettings() noexcept {
    using namespace BakeLightingRun_cpp;
    config::ConfigContext* settings = command_.assets->settings;
    if (settings != nullptr) {
        auto applied = ApplyProjectEngineSettings(output_, allocator_, BakeLightingName, *settings,
                                                  platform::PhysicalFileSystem(),
                                                  session_.layout.ConfigDirectory());
        if (!applied || applied.Value() != ContinueCommand) {
            return applied;
        }
    }

    if (const auto* lighting = FindSettings<StaticLightingSettings>(settings)) {
        isLowQualitySupported_ = lighting->supportLowQualityLightmaps;
    }

    // 다른 클래스로 열면 레벨의 WorldSettings가 바뀌므로 대신하지 않는다.
    if (const auto* classes = FindSettings<WorldClassesSettings>(settings)) {
        WorldSettingsClassFailure why{};
        auto resolved = ResolveWorldSettingsClass(session_.types.Types(),
                                                  classes->worldSettingsClass.View(), &why);
        if (!resolved) {
            return Refuse(resolved.Error(), classes->worldSettingsClass.View(),
                          WorldSettingsClassFailureReason(why));
        }

        worldSettingsType_ = resolved.Value();
    }

    return nuggets_.Open(output_, BakeLightingName, session_.layout.Root());
}

Result<int32> BakeLightingRun::ReadProfile() noexcept {
    EditorPackageSet& packages = session_.service->Packages();
    StringBuilder<LineBytes> engineConfig(allocator_);
    if (auto made = engineConfig.TryAppendFormat("{}/Config", session_.layout.EngineDirectory());
        !made) {
        return Result<int32>::Failure(made.Error());
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    const TargetProfileContext context{&allocator_,
                                       &files,
                                       &packages.Registry(),
                                       packages.Access(),
                                       &session_.types.Types(),
                                       engineConfig.View(),
                                       session_.layout.ConfigDirectory()};
    // 에디터와 같은 호스트 프로필이다. 대상 플랫폼의 형식 대체가 굽는 값을 바꾸지 않게 한다.
    if (auto read = ReadHostTargetProfile(context, {}, profile_, session_.diagnostics, nullptr);
        !read) {
        for (usize index = 0; index < session_.diagnostics.Count(); ++index) {
            const auto entry = session_.diagnostics.Get(index);
            auto written = Fail(output_, allocator_, BakeLightingName, 1, "{}: {}: {}",
                                AssetTextDiagnosticName(entry.code), entry.path, entry.message);
            if (!written) {
                return written;
            }
        }

        return Refuse(read.Error(), engineConfig.View(), "cannot read the host target profile");
    }

    if (auto loaded = LoadMaterialCookFormats(allocator_, formats_); !loaded) {
        return Refuse(loaded.Error(), engineConfig.View(), "cannot read the shader formats");
    }

    return Result<int32>::Success(ContinueCommand);
}

Result<int32> BakeLightingRun::OpenLevels() noexcept {
    using namespace BakeLightingRun_cpp;
    EditorLevelWorldDesc desc;
    desc.packages = &session_.service->Packages();
    desc.types = &session_.types.Types();
    desc.names = &session_.types.Names();
    desc.settings = command_.assets->settings;
    desc.worldSettingsType = worldSettingsType_;
    desc.name = "BakeLighting";
    desc.context = BakeWorldContext;
    if (auto opened = world_.Open(desc); !opened) {
        return Refuse(opened.Error(), session_.layout.Root(), "cannot create the bake World");
    }

    for (usize index = 0; index < arguments_.levels.Size(); ++index) {
        auto code = OpenLevel(arguments_.levels[index], index == 0);
        if (!code || code.Value() != ContinueCommand) {
            return code;
        }
    }

    return Result<int32>::Success(ContinueCommand);
}

bool BakeLightingRun::ResolveLevel(StringView name, AssetId& id, Result<int32>& code) noexcept {
    if (!name.StartsWith("/", StringComparison::CaseSensitive)) {
        auto parsed = AssetId::TryParse(name);
        if (!parsed || parsed.Value().IsNull()) {
            code = Refuse(ErrorCode::InvalidArgument, name, "not a level path or AssetId");
            return false;
        }

        id = parsed.Value();
        return true;
    }

    auto path = ParseLogicalPath(allocator_, name);
    if (!path) {
        code = Refuse(path.Error(), name, "not a level path or AssetId");
        return false;
    }

    auto entry = session_.service->Index().FindByPath(path.Value());
    if (!entry) {
        code = Refuse(entry.Error(), name, "no package");
        return false;
    }

    id = entry.Value()->id;
    return true;
}

Result<int32> BakeLightingRun::OpenLevel(StringView name, bool isMain) noexcept {
    AssetId id;
    auto code = Result<int32>::Success(ContinueCommand);
    if (!ResolveLevel(name, id, code)) {
        return code;
    }

    AssetDiagnostic diagnostic;
    auto opened = world_.OpenLevel(id, isMain, &diagnostic);
    if (!opened) {
        return diagnostic.code == AssetDiagnosticCode::None ||
                       opened.Error() == ErrorCode::OutOfMemory
                   ? Refuse(opened.Error(), name, "cannot open the level")
                   : Fail(output_, allocator_, BakeLightingName, BakeLightingCheckFailed,
                          "{}: {}: cannot open the level", AssetDiagnosticName(diagnostic.code),
                          name);
    }

    // 까닭은 레벨을 연 쪽이 경고 로그로 남겼다.
    const LevelOpenResult& result = opened.Value();
    if (result.readOnly) {
        return Fail(output_, allocator_, BakeLightingName, BakeLightingCheckFailed,
                    "{}: the level did not open completely, so its lighting would be wrong", name);
    }

    // 이런 레벨은 저장할 수 없다. 처음 굽는 레벨이면 다 구운 뒤에야 연결을 저장하지 못한다.
    const EditorPackageInfo* package = session_.service->Packages().Find(id);
    if (package != nullptr && !package->unresolved.IsEmpty()) {
        return Fail(output_, allocator_, BakeLightingName, BakeLightingCheckFailed,
                    "{}: {}: the level refers to {} missing assets (first {})",
                    AssetDiagnosticName(AssetDiagnosticCode::MissingDependency), name,
                    package->unresolved.Size(), package->unresolved[0].target);
    }

    if (result.failedPlacements != 0) {
        auto warned = Fail(output_, allocator_, BakeLightingName, 0,
                           "warning: {}: {} prefabs could not be opened and are not in the "
                           "lighting",
                           name, result.failedPlacements);
        if (!warned) {
            return warned;
        }
    }

    if (arguments_.onlyLevels.IsEmpty() || arguments_.onlyLevels.Contains(name)) {
        if (auto pushed = buildLevels_.TryPushBack(result.level); !pushed) {
            return Result<int32>::Failure(pushed.Error());
        }
    }

    return code;
}

LightBakeRequest BakeLightingRun::MakeRequest() noexcept {
    LightBakeRequest request;
    request.buildLevels = buildLevels_.View();
    request.assets = session_.service.Get();
    // --out-only는 프로젝트를 읽기로만 열어 잠금을 잡지 않는다.
    request.lock = session_.lock.IsHeldFor(session_.layout) ? &session_.lock : nullptr;
    request.intermediateDirectory = session_.layout.IntermediateDirectory();
    request.profile = &profile_;
    request.formats = formats_.View();
    request.scheduler = scheduler_.Get();
    request.nuggets = &nuggets_.Get();
    request.supportLowQualityLightmaps = isLowQualitySupported_;
    request.overrides = arguments_.overrides;
    request.threads = arguments_.threads;
    // 이 World는 메시를 읽지 않아 bounds를 모른다. 레벨은 저장된 그대로다.
    request.streamingRows = LevelStreamingRowSource::SavedLevel;
    request.skipIfCurrent = arguments_.isOnlyIfStale;
    request.keepIntermediate = arguments_.isKeepingIntermediate;
    request.outputDirectory = outputDirectory_.View();
    request.workerPath = command_.workerPath;
    request.extraWorkerArguments = command_.extraWorkerArguments;
    return request;
}

Result<int32> BakeLightingRun::Bake() noexcept {
    using namespace BakeLightingRun_cpp;
    if (!arguments_.outputDirectory.IsEmpty()) {
        auto absolute = AbsoluteCommandPath(allocator_, arguments_.outputDirectory);
        if (!absolute) {
            return Refuse(absolute.Error(), arguments_.outputDirectory,
                          "cannot resolve the output folder");
        }

        outputDirectory_ = Move(absolute.Value());
    }

    LightBakeSession bake;
    auto ended = BakeWithProgress(bake);
    if (!ended || ended.Value() != ContinueCommand) {
        return ended;
    }

    const LightBakeOutcome& outcome = bake.Outcome();
    auto saved = SaveLinkedLevels(outcome);
    if (!saved) {
        return Result<int32>::Failure(saved.Error());
    }

    BakeLightingReport report{allocator_, output_,
                              arguments_.progress.mode == CommandProgressMode::Jsonl
                                  ? CommandletStream::Error
                                  : CommandletStream::Output,
                              world_.Get(), session_.service->Index()};
    if (auto written = report.Write(outcome); !written) {
        return Result<int32>::Failure(written.Error());
    }

    if (outcome.error == ErrorCode::OutOfMemory) {
        return Result<int32>::Failure(outcome.error);
    }

    const int32 code = ExitCodeOf(outcome.result);
    return Result<int32>::Success(code == 0 && !saved.Value() ? BakeLightingPublishFailed : code);
}

Result<int32> BakeLightingRun::BakeWithProgress(LightBakeSession& bake) noexcept {
    using namespace BakeLightingRun_cpp;
    CommandProgress progress;
    if (auto started = progress.Start(allocator_, arguments_.progress, command_.progress);
        !started) {
        return Refuse(started.Error(), "progress", "cannot start the progress output");
    }

    // 실패는 Outcome에도 있다. 보고가 함께 쓴다.
    (void)bake.Start(world_.Get(), MakeRequest());
    while (bake.IsRunning()) {
        (void)bake.Update(&world_.Get());
        platform::SleepFor(UpdateIntervalMilliseconds);
    }

    progress.Flush();
    progress.Stop();
    return Result<int32>::Success(ContinueCommand);
}

Result<bool> BakeLightingRun::SaveLinkedLevels(const LightBakeOutcome& outcome) noexcept {
    bool areAllSaved = true;
    for (const BakePublishLevelResult& level : outcome.levels) {
        if (!level.isPublished || !level.isLevelModified) {
            continue;
        }

        // 본문은 다시 만들지 않는다. 연 패키지에서 바뀐 것은 자료를 가리키는 칸뿐이다.
        AssetDiagnostic diagnostic;
        auto saved = session_.service->Packages().Save(
            level.level, session_.lock, EditorSaveOptions{}, &session_.warnings, &diagnostic);
        if (saved) {
            continue;
        }

        if (saved.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(saved.Error());
        }

        areAllSaved = false;
        auto entry = session_.service->Index().FindById(level.level);
        const StringView path = entry ? entry.Value()->path.View() : StringView("level");
        auto written = WriteFailure(output_, allocator_, BakeLightingName, path,
                                    session_.diagnostics, diagnostic, saved.Error());
        if (written) {
            written = Fail(output_, allocator_, BakeLightingName, 0,
                           "{}: the baked lighting is saved but the level does not use it yet; "
                           "bake it again after fixing the problem",
                           path);
        }

        if (!written) {
            return Result<bool>::Failure(written.Error());
        }
    }

    auto warned = WriteWarnings(output_, allocator_, BakeLightingName, session_.warnings);
    return warned ? Result<bool>::Success(areAllSaved) : Result<bool>::Failure(warned.Error());
}

} // namespace rocks::commandlet_host
