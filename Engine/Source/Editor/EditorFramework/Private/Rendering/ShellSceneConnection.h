#pragma once

#include <AssetRuntime/AssetLoader.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedPackageIo.h>
#include <AssetRuntime/StreamedBulk.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Platform/AsyncFile.h>
#include <Task/WorkerScheduler.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiWindowHost/Text/UiFontSourceId.h>

namespace rocks {

class AssetPackagePreparer;
class AssetPrepareService;
class ModuleLoader;
class NamePool;
class RenderSceneCaches;
class RenderSceneConnection;
class RenderSceneEngineSubsystem;
class StringBuilderBase;
class TextureRenderCache;
class TypeRegistry;

} // namespace rocks

namespace rocks::ui {

class FontText;
class TextShaper;
class UiAssetBrushes;
class UiAssetFonts;
class UiAssetResolver;

} // namespace rocks::ui

namespace rocks::editor {

class EditorLevelSession;
class ShellAssetSource;
class ShellOuterSubsystems;
class ShellSceneRendering;

// 셸 viewport 장면 재료다(Docs/Design/RocksStrata 37장 37.13절 1 — UE 에디터가 GEditor의 에셋
// 로더와 FScene으로 편집 World를 그리는 자리). 에디터 에셋 원천의 준비 서비스로 AssetManager를
// 세우고(준비자 모드 — Tryout Engine의 EngineAssets와 같은 규칙), 텍스처·장면 캐시와 렌더 장면
// 연결을 만들어 셸 장면 렌더 서비스에 붙인다. 편집 World는 바깥 subsystem 표의 두 키로 연결
// (RenderSceneEngineSubsystem)과 AssetManager(ComponentAssetLoader 계약 키)를 찾는다(STD194).
//
// 사용 예(RunWindows):
//   ShellSceneConnection sceneConnection(allocator, modules, assets.Types(), assets.Names(),
//                                        scenes, outerSubsystems, &font);
//   ...
//   assetSource.Start(settings, backend, plugins, scriptProgram);
//   sceneConnection.Start(assetSource, levels.Session());   // 루프 전 — 레벨이 열리기 전
//   ...프레임 갱신마다 assetSource.Tick() 바로 뒤 sceneConnection.PumpAssets()...
//
// font는 게임 글자를 그릴 글꼴이다. 화면 글자를 그리지 않는 명령(ShellCommandletRun)은 null을 준다.
// 그러면 게임 글꼴 에셋을 읽지 않고, GameFonts()는 null, MakeGameTextShaper()는 Unsupported다.
//
// 수명: 생성자 인자는 이 객체보다 오래 산다(장면 서비스·바깥 표·셸 에셋 재료·원천·글꼴). 레벨
// 재료(편집 World)보다 먼저 만들어 나중에 부순다 — 소멸이 37.13절 5 순서로 놓는다. 스레드: 셸 UI
// 스레드 전용이다.
class ShellSceneConnection {
public:
    ShellSceneConnection(Allocator& allocator, ModuleLoader& modules, TypeRegistry& types,
                         NamePool& names, ShellSceneRendering& scenes, ShellOuterSubsystems& outer,
                         ui::FontText* font) noexcept;
    // 37.13절 5 순서로 놓는다(남은 제거 프레임을 보내고 lane이 끝낼 때까지 기다리기 → 서비스에서
    // 떼기 → 바깥 표 → 연결 → 캐시 → AssetManager → 준비자 → loader → IO). 남은 연결 World가 있으면
    // 수를 Error로 남긴다(편집 World가 먼저 부서져야 한다).
    ~ShellSceneConnection() noexcept;

    ShellSceneConnection(const ShellSceneConnection&) = delete;
    ShellSceneConnection& operator=(const ShellSceneConnection&) = delete;

    // 재료를 세운다(37.13절 1). 원천이 돌지 않으면 Warning 한 줄 뒤 꺼진 채다(STD193 — viewport는
    // 안내 글). levels에 이미 열린 레벨이 있으면 계약 위반이라 Error 뒤 세우지 않는다(연결은 늘
    // 레벨보다 먼저 선다 — 재등록 길이 없다). 재료 하나가 실패하면 단계와 오류를 Error 한 줄로
    // 남기고 만든 것을 역순으로 놓는다. 두 번째 호출은 무동작이다.
    void Start(const ShellAssetSource& source, const EditorLevelSession& levels) noexcept;

    // AssetManager를 Pump하고 GC를 한 걸음 돌린다(37.13절 4 — 원천 Tick 바로 뒤). 서지 않았으면
    // 무동작이다. Pump 실패는 같은 오류가 이어지면 처음 한 번 Error다.
    void PumpAssets() noexcept;

    // viewport 에셋 일이 남았는가다(셸 background update가 유휴 대기를 줄인다 — 37.13절 4): 연결
    // 준비 대기, 메시·머티리얼·텍스처 로드·업로드 대기, 돌릴 GC. 서지 않았으면 거짓이다. 텍스처의
    // 큰 mip은 들지 않는다(움직이는 물체가 있으면 끝나지 않을 수 있다 — AreTexturesSettled).
    bool HasPendingWork() const noexcept;

    // 재료가 서 있는가다.
    bool IsRunning() const noexcept {
        return connection_.Get() != nullptr;
    }

    // viewport AssetManager다(서지 않았으면 null — self-test가 loader 묶임을 본다).
    AssetManager* Manager() const noexcept {
        return manager_.Get();
    }

    // 게임 위젯이 쓰는 텍스처와 머티리얼 에셋을 푸는 해석기다. 장면과 같은 GPU 텍스처를 쓰고,
    // 저장하지 않은 편집도 같이 보인다. 서지 않았으면 null이다. 이 객체보다 먼저 뗀다(Tryout 게임
    // 화면).
    ui::UiAssetResolver* UiAssets() const noexcept;

    // 게임 글자의 셰이퍼를 만든다. 글리프 그림은 셸 글꼴과 나눠 쓰고, 게임 위젯이 고른 글꼴 에셋을
    // 이 AssetManager에서 읽는다. 글꼴을 고르지 않은 글자는 defaultFont로 그린다
    // (DefaultGameFont). 그 글꼴이 바뀌어도 셸의 글자는 다시 셰이핑하지 않는다. 셰이퍼와 그것을 쓴
    // 글자가 이 객체보다 먼저 사라져야 한다.
    // 오류: 서지 않았으면 NotReady, 글꼴 없이 만들었으면 Unsupported, 할당 실패.
    Result<SharedPtr<ui::TextShaper>> MakeGameTextShaper(ui::UiAssetKey defaultFont) const noexcept;

    // 게임 글자의 글꼴 에셋을 읽는 곳이다. 게임이 도는 동안 기본 글꼴을 쥐어(Acquire) 첫 글자를
    // 쓰기 전에 읽게 한다. 이 객체보다 먼저 Release한다. 서지 않았거나 글꼴 없이 만들었으면
    // null이다.
    ui::UiAssetFonts* GameFonts() const noexcept;

private:
    // 게임 글자의 글꼴 소스를 만들어 font_에 붙인다. 글꼴이 없으면 하는 일이 없다.
    Result<void> BuildGameText() noexcept;
    // 재료를 만드는 순서다. 실패하면 stage에 단계 이름을 쓴다.
    Result<void> Build(AssetPrepareService& service, StringBuilderBase& stage) noexcept;
    // 만든 것을 역순으로 놓는다(소멸·Start 실패).
    void Teardown() noexcept;
    // 풀린 패키지가 있으면 Registry GC를 한 걸음 돌린다(EngineAssets StepGarbageCollection 규칙).
    void StepGarbageCollection() noexcept;

    Allocator& allocator_;
    ModuleLoader& modules_;
    TypeRegistry& types_;
    NamePool& names_;
    ShellSceneRendering& scenes_;
    ShellOuterSubsystems& outer_;
    ui::FontText* font_;
    bool started_ = false;
    AssetPrepareService* service_ = nullptr;
    AssetPackagePreparer* preparer_ = nullptr;
    platform::AsyncIoContext io_;
    bool ioStarted_ = false;
    UniquePtr<AsyncCookedPackageIo> files_;
    UniquePtr<AsyncStreamedBulkIo> streamedFiles_;
    UniquePtr<WorkerScheduler> scheduler_;
    UniquePtr<WorkerSchedulerLoaderWorker> worker_;
    UniquePtr<AssetManager> manager_;
    UniquePtr<TextureRenderCache> textures_;
    UniquePtr<RenderSceneCaches> caches_;
    UniquePtr<ui::UiAssetBrushes> brushes_;
    // 해석기가 아직 읽는 에셋이 있다.
    bool brushesLoading_ = false;
    // 게임 위젯의 글꼴 에셋과, 그것을 font_에 붙인 번호다.
    UniquePtr<ui::UiAssetFonts> fonts_;
    ui::UiFontSourceId fontSource_ = ui::UiFontSourceId::None;
    UniquePtr<RenderSceneConnection> connection_;
    UniquePtr<RenderSceneEngineSubsystem> engineSubsystem_;
    // 바깥 표에 넣은 키다(Teardown이 그것만 지운다).
    bool outerEngineAdded_ = false;
    bool outerManagerAdded_ = false;
    // 마지막으로 남긴 Pump 오류다(같은 오류가 이어지면 다시 남기지 않는다).
    ErrorCode reportedPumpError_ = ErrorCode::None;
    // GC를 돌릴 일이 있다(풀린 패키지·남은 Discard 객체 재시도).
    bool gcPending_ = false;
    // cycle 도중 풀린 패키지가 있었다(끝나면 한 번 더 돈다).
    bool releasedDuringCycle_ = false;
    // Discard된 객체가 남아 재시도를 기다린다(lingerStart_부터 단조 시계로 잰다).
    bool lingering_ = false;
    uint64 lingerStart_ = 0;
};

} // namespace rocks::editor
