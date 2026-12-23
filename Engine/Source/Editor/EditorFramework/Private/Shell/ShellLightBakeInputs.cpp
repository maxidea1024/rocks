#include "ShellLightBakeInputs.h"

#include <AssetDatabase/ProjectLayout.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <Ignis/LightBakeRequest.h>
#include <MaterialCook/MaterialCookFormats.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Platform/Thread.h>
#include <ReflectionText/TextDiagnostics.h>

namespace rocks::editor {

namespace ShellLightBakeInputs_cpp {

namespace {

// 프로필의 타입을 가진 모듈이다.
constexpr StringView CookerModule = "AssetCooker";
constexpr usize PathBytes = 260;
constexpr uint32 NuggetDrainMilliseconds = 10000;
// UI와 렌더 스레드의 몫으로 남기는 논리 프로세서 수다.
constexpr uint32 ReservedProcessors = 2;

} // namespace

} // namespace ShellLightBakeInputs_cpp

ShellLightBakeInputs::ShellLightBakeInputs(Allocator& allocator) noexcept
    : allocator_(allocator), profile_(allocator), formats_(allocator),
      nuggets_(allocator, platform::PhysicalFileSystem(), clock_), scheduler_(allocator) {
}

ShellLightBakeInputs::~ShellLightBakeInputs() {
    using namespace ShellLightBakeInputs_cpp;
    if (hasNuggets_) {
        nuggets_.Shutdown(NuggetDrainMilliseconds);
    }

    if (hasWorkers_) {
        (void)scheduler_.Shutdown();
    }
}

Result<void> ShellLightBakeInputs::Open(ModuleLoader& modules, TypeRegistry& types,
                                        EditorAssetSession& session) noexcept {
    using namespace ShellLightBakeInputs_cpp;
    if (const ModuleLoadReport loaded = modules.Load(CookerModule); !loaded.IsOk()) {
        const ErrorCode error =
            loaded.error != ErrorCode::None ? loaded.error : ErrorCode::Unsupported;
        Log::Error(LogEditorFramework, "Lighting cannot be built without module {Module} ({Error})",
                   CookerModule, ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    if (auto read = ReadProfile(types, session); !read) {
        return read;
    }

    if (auto loaded = LoadMaterialCookFormats(allocator_, formats_); !loaded) {
        Log::Error(LogEditorFramework,
                   "The shader formats for building lighting could not be read ({Error})",
                   ErrorCodeName(loaded.Error()));
        return loaded;
    }

    if (auto opened = OpenNuggets(session.Layout().Root()); !opened) {
        return opened;
    }

    const uint32 processors = platform::LogicalProcessorCount();
    if (processors > ReservedProcessors) {
        WorkerSchedulerConfig config;
        config.workerCount = processors - ReservedProcessors;
        auto started = scheduler_.Start(config);
        hasWorkers_ = started.IsOk();
        if (!started) {
            Log::Warning(LogEditorFramework, "Lighting is prepared without workers ({Error})",
                         ErrorCodeName(started.Error()));
        }
    }

    return Result<void>::Success();
}

void ShellLightBakeInputs::Fill(LightBakeRequest& request) noexcept {
    request.profile = &profile_;
    request.formats = formats_.View();
    request.scheduler = hasWorkers_ ? &scheduler_ : nullptr;
    request.nuggets = &nuggets_;
}

Result<void> ShellLightBakeInputs::ReadProfile(TypeRegistry& types,
                                               EditorAssetSession& session) noexcept {
    using namespace ShellLightBakeInputs_cpp;
    StringBuilder<PathBytes> engineConfig(allocator_);
    if (auto made = engineConfig.TryAppendFormat("{}/Config", session.Layout().EngineDirectory());
        !made) {
        return made;
    }

    EditorPackageSet& packages = session.Packages();
    reflection_text::TextDiagnostics diagnostics(allocator_);
    const TargetProfileContext context{&allocator_,
                                       &platform::PhysicalFileSystem(),
                                       &packages.Registry(),
                                       packages.Access(),
                                       &types,
                                       engineConfig.View(),
                                       session.Layout().ConfigDirectory()};
    auto read = ReadHostTargetProfile(context, {}, profile_, diagnostics, nullptr);
    if (read) {
        return read;
    }

    for (usize index = 0; index < diagnostics.Count(); ++index) {
        const reflection_text::TextDiagnostic item = diagnostics.Get(index);
        Log::Error(LogEditorFramework, "Host target profile: {Path}: {Message}", item.path,
                   item.message);
    }

    Log::Error(LogEditorFramework,
               "The host target profile for building lighting could not be read ({Error})",
               ErrorCodeName(read.Error()));
    return read;
}

Result<void> ShellLightBakeInputs::OpenNuggets(StringView projectRoot) noexcept {
    NuggetSettingsFailure failure;
    auto settings =
        ReadNuggetCacheSettings(allocator_, platform::PhysicalFileSystem(), projectRoot, &failure);
    if (!settings) {
        Log::Error(LogEditorFramework,
                   "The nugget settings of {Root} were rejected at line {Line}, column {Column} "
                   "({Error})",
                   projectRoot, failure.line, failure.column, ErrorCodeName(settings.Error()));
        return Result<void>::Failure(settings.Error());
    }

    // 캐시가 필수인 설정에서만 실패한다.
    if (auto opened = nuggets_.Open(settings.Value(), projectRoot); !opened) {
        Log::Error(LogEditorFramework,
                   "The nugget cache for building lighting could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        return opened;
    }

    hasNuggets_ = true;
    if (nuggets_.OpenError() != ErrorCode::None) {
        Log::Warning(LogEditorFramework, "Lighting is built without the nugget cache ({Error})",
                     ErrorCodeName(nuggets_.OpenError()));
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
