#include "ShellSceneConnection.h"

#include "../Shell/ShellAssetSource.h"
#include "../Shell/ShellOuterSubsystems.h"

#include <AssetRuntime/AssetPrepareService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetManager.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ProjectShaderSettings.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>
#include <UiWorld/UiAssetBrushes.h>
#include <UiWorld/UiAssetFonts.h>
#include <World/Subsystem.h>
#include <WorldIntegration/Rendering/RenderSceneCaches.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>
#include <WorldIntegration/Rendering/SceneLoadsInFlight.h>

// 셸 viewport 장면 재료다(Docs/Design/RocksStrata 37장 37.13절 1·4·5).
namespace rocks::editor {

namespace {

// IO worker 수다(셸 UI·렌더 lane·원천 worker 몫을 남긴다 — 37.13절 1).
constexpr uint32 ShellSceneIoWorkers = 2;
// loader worker 수다(같은 까닭).
constexpr uint32 ShellSceneLoaderWorkers = 2;
// 단계 이름 칸 크기다.
constexpr usize ShellSceneStageBytes = 64;
// Discard된 객체가 남았을 때 GC를 다시 돌리기까지의 시간(초)이다(EngineAssets
// asset.gc.retry_seconds 기본값과 같다 — 셸 프레임은 간격이 고르지 않아 단조 시계로 잰다).
constexpr double ShellSceneGcRetrySeconds = 60.0;

Result<void> ShellSceneStageFailure(StringBuilderBase& stage, StringView name,
                                    ErrorCode error) noexcept {
    stage.Clear();
    (void)stage.TryAppend(name);
    return Result<void>::Failure(error);
}

} // namespace

ShellSceneConnection::ShellSceneConnection(Allocator& allocator, ModuleLoader& modules,
                                           TypeRegistry& types, NamePool& names,
                                           ShellSceneRendering& scenes, ShellOuterSubsystems& outer,
                                           ui::FontText* font) noexcept
    : allocator_(allocator), modules_(modules), types_(types), names_(names), scenes_(scenes),
      outer_(outer), font_(font) {
}

ShellSceneConnection::~ShellSceneConnection() noexcept {
    Teardown();
}

void ShellSceneConnection::Start(const ShellAssetSource& source,
                                 const EditorLevelSession& levels) noexcept {
    if (started_) {
        return;
    }

    started_ = true;
    if (!source.IsRunning()) {
        Log::Warning(LogEditorFramework,
                     "The level viewport cannot draw the scene: no editor asset source");
        return;
    }

    // 원천이 돌면 준비 서비스가 등록돼 있다(없으면 원천 계약 위반 — Warning이 아니라 Error).
    auto* service = modules_.Services().Find<AssetPrepareService>();
    if (service == nullptr) {
        Log::Error(LogEditorFramework,
                   "The level viewport cannot draw the scene: the running editor asset source "
                   "has no asset prepare service");
        return;
    }

    // 연결은 늘 레벨보다 먼저 선다(37.13절 1 — 열린 World를 나중에 다시 등록하는 길이 없다).
    if (levels.IsOpen()) {
        Log::Error(LogEditorFramework,
                   "The level viewport scene must start before a level opens; it stays off");
        return;
    }

    char stageText[ShellSceneStageBytes];
    FixedStringBuilder stage{Span<char>(stageText)};
    if (auto built = Build(*service, stage); !built) {
        Log::Error(LogEditorFramework,
                   "The level viewport scene could not start at {Stage} ({Error})", stage.View(),
                   ErrorCodeName(built.Error()));
        Teardown();
    }
}

Result<void> ShellSceneConnection::Build(AssetPrepareService& service,
                                         StringBuilderBase& stage) noexcept {
    service_ = &service;
    if (auto started = io_.Start(platform::DefaultAsyncIoBackend(), ShellSceneIoWorkers);
        !started) {
        return ShellSceneStageFailure(stage, "io context", FileErrorCode(started));
    }

    ioStarted_ = true;
    auto files = UniquePtr<AsyncCookedPackageIo>::TryMake(allocator_, allocator_, io_);
    if (!files) {
        return ShellSceneStageFailure(stage, "package io", files.Error());
    }

    files_ = Move(files.Value());
    auto streamed = UniquePtr<AsyncStreamedBulkIo>::TryMake(allocator_, allocator_, io_);
    if (!streamed) {
        return ShellSceneStageFailure(stage, "streamed bulk io", streamed.Error());
    }

    streamedFiles_ = Move(streamed.Value());
    auto scheduler = UniquePtr<WorkerScheduler>::TryMake(allocator_, allocator_);
    if (!scheduler) {
        return ShellSceneStageFailure(stage, "loader scheduler", scheduler.Error());
    }

    scheduler_ = Move(scheduler.Value());
    WorkerSchedulerConfig schedulerConfig;
    schedulerConfig.workerCount = ShellSceneLoaderWorkers;
    if (auto started = scheduler_->Start(schedulerConfig); !started) {
        return ShellSceneStageFailure(stage, "loader scheduler", started.Error());
    }

    auto worker =
        UniquePtr<WorkerSchedulerLoaderWorker>::TryMake(allocator_, *scheduler_, allocator_);
    if (!worker) {
        return ShellSceneStageFailure(stage, "loader worker", worker.Error());
    }

    worker_ = Move(worker.Value());
    auto preparer = service.CreatePreparer();
    if (!preparer) {
        return ShellSceneStageFailure(stage, "asset preparer", preparer.Error());
    }

    preparer_ = preparer.Value();
    // AssetManager(준비자 모드 — Tryout Engine의 EngineAssets와 같은 생성 함수, 22.4.1 AS5e2).
    EngineAssetManagerDesc desc;
    desc.allocator = &allocator_;
    desc.types = &types_;
    desc.names = &names_;
    desc.manifest = &service.Manifest();
    desc.cookedRoot = service.CookedRoot();
    desc.runtimeProfile = service.Manifest().profileId.View();
    desc.io = files_.Get();
    desc.streamedIo = streamedFiles_.Get();
    desc.worker = worker_.Get();
    desc.preparer = preparer_;
    // inFrame은 두지 않는다 — 셸은 LoadBlocking을 쓰지 않는다(컴포넌트 로더는 비동기 요청뿐이다).
    // UI 스레드에서 막는 로드를 더하면 프레임 판정을 함께 건다.
    if (auto made = CreateEngineAssetManager(desc, manager_, nullptr); !made) {
        return ShellSceneStageFailure(stage, "asset manager", made.Error());
    }

    auto textures = UniquePtr<TextureRenderCache>::TryMake(
        allocator_, allocator_, *manager_, scenes_.Lane(), scenes_.Device(), scheduler_.Get());
    if (!textures) {
        return ShellSceneStageFailure(stage, "texture cache", textures.Error());
    }

    textures_ = Move(textures.Value());
    auto caches = UniquePtr<RenderSceneCaches>::TryMake(allocator_, allocator_, *manager_,
                                                        scenes_.Lane(), *textures_);
    if (!caches) {
        return ShellSceneStageFailure(stage, "scene caches", caches.Error());
    }

    caches_ = Move(caches.Value());
    auto brushes = UniquePtr<ui::UiAssetBrushes>::TryMake(
        allocator_, allocator_, types_, service.Manifest(), *textures_, caches_->Materials(),
        scenes_.UiRenderer());
    if (!brushes) {
        return ShellSceneStageFailure(stage, "game ui assets", brushes.Error());
    }

    brushes_ = Move(brushes.Value());
    if (auto made = BuildGameText(); !made) {
        return ShellSceneStageFailure(stage, "game text", made.Error());
    }

    auto connection =
        UniquePtr<RenderSceneConnection>::TryMake(allocator_, allocator_, *caches_, scenes_.Lane());
    if (!connection) {
        return ShellSceneStageFailure(stage, "scene connection", connection.Error());
    }

    connection_ = Move(connection.Value());
    connection_->SetStaticLighting(
        render::ProjectShaderSettingsFrom(service.Manifest().shaderSettings).allowStaticLighting);
    if (auto started = connection_->Start(); !started) {
        return ShellSceneStageFailure(stage, "scene connection", started.Error());
    }

    // 실행 중에 값을 바꾸는 머티리얼도 게임 UI에 그린다.
    brushes_->AttachRuntimeMaterials(&connection_->RuntimeMaterials());
    // 원천 실행이라 기본 머티리얼 셰이더 묶음 게시를 기다린다(MDS-3c — 셸 엔진 셰이더 호스트).
    connection_->AttachShaderHost(modules_.Services().Find<render::EngineShaderHost>());
    auto engineSubsystem = UniquePtr<RenderSceneEngineSubsystem>::TryMake(allocator_, allocator_);
    if (!engineSubsystem) {
        return ShellSceneStageFailure(stage, "engine scene slot", engineSubsystem.Error());
    }

    engineSubsystem_ = Move(engineSubsystem.Value());
    engineSubsystem_->Attach(connection_.Get());
    // 바깥 표 값은 typed 조회가 되돌리는 형의 포인터다(GetEngineSubsystem은 EngineSubsystem*).
    EngineSubsystem* engineBase = engineSubsystem_.Get();
    if (auto added = outer_.Add(SubsystemKeyOf<RenderSceneEngineSubsystem>(), engineBase); !added) {
        return ShellSceneStageFailure(stage, "outer render scene", added.Error());
    }

    outerEngineAdded_ = true;
    // ComponentAssetLoader 계약 키다(EngineRuntime 33장 — 값은 AssetManager*).
    if (auto added = outer_.Add(SubsystemKeyOf<AssetManager>(), manager_.Get()); !added) {
        return ShellSceneStageFailure(stage, "outer asset manager", added.Error());
    }

    outerManagerAdded_ = true;
    scenes_.AttachConnection(connection_.Get(), caches_.Get(), textures_.Get());
    return Result<void>::Success();
}

Result<void> ShellSceneConnection::BuildGameText() noexcept {
    if (font_ == nullptr) {
        return Result<void>::Success();
    }

    auto fonts = UniquePtr<ui::UiAssetFonts>::TryMake(allocator_, allocator_, *manager_);
    if (!fonts) {
        return Result<void>::Failure(fonts.Error());
    }

    fonts_ = Move(fonts.Value());
    auto source = font_->AddFontSource(*fonts_);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    fontSource_ = source.Value();
    return Result<void>::Success();
}

void ShellSceneConnection::PumpAssets() noexcept {
    if (manager_.Get() == nullptr || connection_.Get() == nullptr) {
        return;
    }

    auto pumped = manager_->Pump();
    if (!pumped) {
        if (pumped.Error() != reportedPumpError_) {
            reportedPumpError_ = pumped.Error();
            Log::Error(LogEditorFramework,
                       "The level viewport assets could not be pumped ({Error})",
                       ErrorCodeName(pumped.Error()));
        }
    } else {
        reportedPumpError_ = ErrorCode::None;
        // 에셋 Registry 객체는 Discard로만 죽는다 — 풀린 패키지가 있을 때만 수집한다(AssetSystem
        // 11.7절 3).
        if (pumped.Value().releasedPackages != 0) {
            gcPending_ = true;
            releasedDuringCycle_ =
                releasedDuringCycle_ || manager_->Registry().CollectionPhase() != GcPhase::Idle;
        }
    }

    // 캐시는 그리기 앞에서 갱신된다. 그 결과를 다음 프레임의 게임 UI가 쓴다.
    brushesLoading_ = brushes_->Update();
    // 창 집합이 이 프레임에 부르는 FontText::BeginFrame이 바뀐 글꼴을 반영한다.
    if (fonts_.Get() != nullptr) {
        (void)fonts_->Update();
    }

    if (!gcPending_ && lingering_) {
        const double waited = static_cast<double>(platform::MonotonicTicks() - lingerStart_) /
                              static_cast<double>(platform::MonotonicTickFrequency());
        if (waited >= ShellSceneGcRetrySeconds) {
            lingering_ = false;
            gcPending_ = true;
        }
    }

    StepGarbageCollection();
}

bool ShellSceneConnection::HasPendingWork() const noexcept {
    if (connection_.Get() == nullptr) {
        return false;
    }

    // 로드·업로드 대기는 캐시 상태로 본다(캐시가 AssetManager에 요청한다 — 37.13절 4). 남은 재시도
    // 시간은 일이 아니다(다음 프레임에 잰다).
    // 머티리얼 셰이더 컴파일이 끝난 것도 프레임이 알아챈다(37.16절 STD321). render target 그리기도
    // 프레임이 돌아야 끝난다. Realtime이 꺼진 view의 가상 텍스처도 그렇다.
    return !connection_->IsReady() || gcPending_ || brushesLoading_ ||
           (fonts_.Get() != nullptr && fonts_->IsLoading()) ||
           SceneLoadsInFlight(*connection_, *caches_, *textures_) ||
           connection_->IsWaitingForMaterialShaders() || connection_->HasRenderTargetDraws() ||
           scenes_.IsWaitingForViews();
}

ui::UiAssetResolver* ShellSceneConnection::UiAssets() const noexcept {
    return brushes_.Get();
}

Result<SharedPtr<ui::TextShaper>>
ShellSceneConnection::MakeGameTextShaper(ui::UiAssetKey defaultFont) const noexcept {
    if (!IsRunning()) {
        return Result<SharedPtr<ui::TextShaper>>::Failure(ErrorCode::NotReady);
    }

    if (font_ == nullptr) {
        return Result<SharedPtr<ui::TextShaper>>::Failure(ErrorCode::Unsupported);
    }

    auto shaper = SharedPtr<ui::FontTextShaper>::TryMake(allocator_, allocator_, *font_,
                                                         fontSource_, defaultFont);
    if (!shaper) {
        return Result<SharedPtr<ui::TextShaper>>::Failure(shaper.Error());
    }

    return Result<SharedPtr<ui::TextShaper>>::Success(Move(shaper.Value()));
}

ui::UiAssetFonts* ShellSceneConnection::GameFonts() const noexcept {
    return fonts_.Get();
}

void ShellSceneConnection::StepGarbageCollection() noexcept {
    if (!gcPending_) {
        return;
    }

    ObjectRegistry& registry = manager_->Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    auto failed = [](ErrorCode error) noexcept {
        // Busy는 열린 생성 트랜잭션·Borrow다(정상 — 다음 프레임에 다시).
        if (error != ErrorCode::Busy) {
            Log::Error(LogEditorFramework, "A level viewport asset GC step failed ({Error})",
                       ErrorCodeName(error));
        }
    };
    if (registry.CollectionPhase() == GcPhase::Idle) {
        if (auto begun = registry.BeginCollection(access); !begun) {
            failed(begun.Error());
            return;
        }

        releasedDuringCycle_ = false;
    }

    auto progress = registry.StepCollection(access);
    if (!progress) {
        failed(progress.Error());
        return;
    }

    if (progress.Value().IsComplete()) {
        // cycle 시작 뒤 풀린 패키지가 더 있었으면 한 번 더 돈다. Discard된 객체가 남았으면(쥔 쪽이
        // 있다) 재시도 시간 뒤에 다시 돈다.
        gcPending_ = releasedDuringCycle_;
        releasedDuringCycle_ = false;
        lingering_ = registry.Stats().destroyRequested != 0;
        lingerStart_ = platform::MonotonicTicks();
    }
}

void ShellSceneConnection::Teardown() noexcept {
    // 37.13절 5 — 서비스에서 떼기 → 바깥 표 → 엔진 쪽 자리 → 연결 → 캐시 Shutdown → AssetManager
    // Shutdown → 캐시·AssetManager 파괴 → 준비자 → loader → IO 순이다. 캐시는 준비 callback이
    // 가리키므로 AssetManager Shutdown이 끝난 뒤 부순다(TextureRenderCache 수명 계약).
    if (connection_.Get() != nullptr && scenes_.SceneConnection() == connection_.Get()) {
        // 사라진 편집 World의 장면과 모든 자원을 렌더러에서 빼고 끝나기를 기다린다(렌더러가 빌린
        // 머티리얼 데이터를 아래에서 놓는다 — 편집 World는 이 객체보다 먼저 부서졌다).
        scenes_.StopConnection();
        scenes_.AttachConnection(nullptr, nullptr, nullptr);
    }

    if (outerManagerAdded_) {
        outer_.Remove(SubsystemKeyOf<AssetManager>());
        outerManagerAdded_ = false;
    }

    if (outerEngineAdded_) {
        outer_.Remove(SubsystemKeyOf<RenderSceneEngineSubsystem>());
        outerEngineAdded_ = false;
    }

    if (engineSubsystem_.Get() != nullptr) {
        engineSubsystem_->Attach(nullptr);
        engineSubsystem_.Reset();
    }

    if (brushes_.Get() != nullptr) {
        brushes_->AttachRuntimeMaterials(nullptr);
    }

    // 남은 연결 World는 연결 소멸이 수를 Error로 남긴다(편집 World가 먼저 부서져야 한다).
    connection_.Reset();
    // 해석기가 잡은 텍스처와 머티리얼을 캐시보다 먼저 놓는다(UiAssetBrushes 수명).
    if (brushes_.Get() != nullptr) {
        brushes_->Shutdown();
    }

    // 게임 글자를 쓰는 Tryout은 먼저 끝났다.
    if (fonts_.Get() != nullptr) {
        font_->RemoveFontSource(fontSource_);
        fontSource_ = ui::UiFontSourceId::None;
        fonts_.Reset();
    }

    if (caches_.Get() != nullptr) {
        caches_->Shutdown();
    }

    if (textures_.Get() != nullptr) {
        textures_->Shutdown();
    }

    if (manager_.Get() != nullptr) {
        if (auto shut = manager_->Shutdown(); !shut) {
            Log::Error(LogEditorFramework,
                       "The level viewport asset manager did not shut down cleanly ({Error})",
                       ErrorCodeName(shut.Error()));
        }
    }

    brushes_.Reset();
    brushesLoading_ = false;
    caches_.Reset();
    textures_.Reset();
    manager_.Reset();
    if (preparer_ != nullptr) {
        service_->DestroyPreparer(*preparer_);
        preparer_ = nullptr;
    }

    worker_.Reset();
    if (scheduler_.Get() != nullptr) {
        if (auto stopped = scheduler_->Shutdown(); !stopped) {
            Log::Error(LogEditorFramework,
                       "The level viewport loader scheduler did not shut down cleanly ({Error})",
                       ErrorCodeName(stopped.Error()));
        }

        scheduler_.Reset();
    }

    streamedFiles_.Reset();
    files_.Reset();
    if (ioStarted_) {
        if (auto stopped = io_.Shutdown(); !stopped) {
            Log::Error(LogEditorFramework,
                       "The level viewport IO context did not shut down cleanly ({Error})",
                       ErrorCodeName(FileErrorCode(stopped)));
        }

        ioStarted_ = false;
    }

    service_ = nullptr;
    gcPending_ = false;
    releasedDuringCycle_ = false;
    lingering_ = false;
}

} // namespace rocks::editor
