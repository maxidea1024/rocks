#include "ShellRenderLane.h"

#include "EditorLaneProcessor.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetRuntime/AssetPrepareService.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ProjectShaderSettings.h>
#include <Renderer/RendererSystemSettings.h>

namespace rocks::editor {

ShellRenderLane::ShellRenderLane(Allocator& allocator, graphics::Device& device) noexcept
    : allocator_(allocator), lane_(allocator, device) {
}

ShellRenderLane::~ShellRenderLane() noexcept {
    ui_.Reset();
    if (!isStarted_) {
        return;
    }

    if (auto shut = lane_.Shutdown(); !shut) {
        // Busy의 원인(남은 handle·Retire·장치 회수 대기 또는 끝나지 않은 lane 작업)을 함께 남긴다.
        const render::RenderLaneStats stats = lane_.Stats();
        Log::Error(LogEditorFramework,
                   "The render lane did not shut down cleanly ({Error}): {Handles} live handles, "
                   "{Retires} retires pending, {DeviceRetires} device retires pending, {Completed} "
                   "of {Posted} tasks completed",
                   ErrorCodeName(shut.Error()), stats.liveHandles, stats.retiresPending,
                   stats.devicePendingRetires, stats.tasksCompleted, stats.tasksPosted);
    }
}

Result<void> ShellRenderLane::Start(ModuleLoader& modules) noexcept {
    // 에디터 lane 처리기는 UI와 장면 렌더러를 한 lane·한 handle 테이블에 연다(37장 STD190). 공유
    // 상수 slot 테이블은 호스트가 서비스로 붙인 엔진 셰이더 호스트의 것이다.
    const auto* shaderHost = modules.Services().Find<render::EngineShaderHost>();
    if (shaderHost == nullptr) {
        Log::Error(LogEditorFramework,
                   "The shell found no engine shader host; the render lane cannot start");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 시작 렌더 설정(render.* 시작 CVar — Renderer 53.1절 FU1)과 연 프로젝트의 셰이더 설정이다.
    render::RendererStartupSettings startup = render::RendererStartupSettingsFromCVars();
    if (const auto* source = modules.Services().Find<AssetPrepareService>()) {
        startup.project = render::ProjectShaderSettingsFrom(source->Manifest().shaderSettings);
        startup.meshDistanceFieldsCooked =
            render::MeshDistanceFieldsCooked(source->Manifest().shaderSettings);
    }

    auto processor = UniquePtr<EditorLaneProcessor>::TryMake(
        allocator_, allocator_, shaderHost->SharedConstantSlots(), startup);
    if (!processor) {
        Log::Error(LogEditorFramework, "The render lane processor could not be allocated ({Error})",
                   ErrorCodeName(processor.Error()));
        return Result<void>::Failure(processor.Error());
    }

    processor_ = Move(processor.Value());
    render::RenderLaneConfig config;
    config.mode = render::RenderLaneMode::Thread;
    config.processor = processor_.Get();
    config.pump = EditorLaneProcessor::Pump();
    if (auto started = lane_.Start(config); !started) {
        Log::Error(LogEditorFramework, "The render lane could not start ({Error})",
                   ErrorCodeName(started.Error()));
        return started;
    }

    isStarted_ = true;
    auto ui =
        UniquePtr<ui::LaneUiRenderer>::TryMake(allocator_, allocator_, lane_, processor_->Ui());
    if (!ui) {
        Log::Error(LogEditorFramework, "The UI renderer could not be allocated ({Error})",
                   ErrorCodeName(ui.Error()));
        return Result<void>::Failure(ui.Error());
    }

    ui_ = Move(ui.Value());
    // Thread lane의 Start는 OnLaneStart를 기다리지 않는다. lane 작업은 차례대로 돌므로 마커 하나를
    // 기다리면 시작 작업이 끝나 있다 — 처리기(UI·장면 렌더러)가 열리지 않았으면 지금 끝낸다(37.10절
    // 1 — 장면 없이 UI만으로 열지 않는다, 원인은 처리기가 Error로 남겼다).
    // 셰이더 캐시가 빈 첫 실행은 엔진 셰이더를 모두 컴파일하느라 lane 대기 진단 상한을 넘길 수
    // 있다. 상한을 넘긴 대기는 실패로 보지 않고 시작 작업이 끝날 때까지 다시 기다린다(37.10절 1).
    uint64 hangReports = lane_.Stats().hangReports;
    Result<void> flushed = ui_->Flush();
    while (!flushed && lane_.Stats().hangReports != hangReports) {
        hangReports = lane_.Stats().hangReports;
        Log::Warning(LogEditorFramework,
                     "The render lane is still starting (engine shaders may be compiling for the "
                     "first time); waiting for it to finish");
        flushed = ui_->Flush();
    }

    if (flushed && !lane_.IsReady()) {
        flushed = Result<void>::Failure(lane_.Failure());
    }

    if (!flushed) {
        Log::Error(LogEditorFramework, "The render lane did not start ({Error})",
                   ErrorCodeName(flushed.Error()));
    }

    return flushed;
}

} // namespace rocks::editor
