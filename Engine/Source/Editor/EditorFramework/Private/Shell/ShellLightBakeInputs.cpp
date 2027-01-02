#include "ShellLightBakeInputs.h"

#include <AssetDatabase/ProjectLayout.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellHostProfile.h>
#include <Ignis/LightBakeRequest.h>
#include <LevelAssetsEditor/SavedInstanceSourceRegistry.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <Platform/Thread.h>

namespace rocks::editor {

namespace ShellLightBakeInputs_cpp {

namespace {

constexpr uint32 NuggetDrainMilliseconds = 10000;
// UI와 렌더 스레드의 몫으로 남기는 논리 프로세서 수다.
constexpr uint32 ReservedProcessors = 2;
// 굽기와, 저장한 인스턴스의 소스 표를 올리는 모듈이 함께 시작하는 모듈이다.
constexpr StringView BakeModule = "Ignis";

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

Result<void> ShellLightBakeInputs::Open(ShellHostProfile& host) noexcept {
    using namespace ShellLightBakeInputs_cpp;
    if (auto read = host.Read(profile_, formats_); !read) {
        return read;
    }

    if (auto opened = OpenNuggets(host.Assets().Layout().Root()); !opened) {
        return opened;
    }

    if (const ModuleLoadReport loaded = host.Modules().Load(BakeModule); !loaded.IsOk()) {
        const ErrorCode error =
            loaded.error != ErrorCode::None ? loaded.error : ErrorCode::Unsupported;
        Log::Error(LogEditorFramework, "Lighting cannot be built without module {Module} ({Error})",
                   BakeModule, ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    savedInstances_ = host.Modules().Services().Find<SavedInstanceSourceRegistry>();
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
    request.savedInstances = savedInstances_;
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
