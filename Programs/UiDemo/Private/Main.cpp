#include "DemoColorThemes.h"
#include "DemoEditorSettings.h"
#include "DemoLog.h"
#include "DemoFiles.h"
#include "DemoProjectSettingsWindow.h"
#include "DemoRasterImages.h"
#include "GameHud.h"
#include "Gallery/GalleryCapture.h"
#include "Gallery/GallerySelfTest.h"
#include "Gallery/ContentBrowser/BrowserAssetType.h"
#include "Gallery/ContentBrowser/BrowserView.h"
#include "Gallery/GalleryTextures.h"
#include "Gallery/GalleryWindow.h"
#include <UiRemoteImage/RemoteImagePresenter.h>
#include "Gallery/OutputLog/LogBuffer.h"
#include "LineSelfTest.h"
#include "SurfaceSelfTest.h"
#include "RemoteImageSelfTest.h"
#include "WebImagesGalleryTest.h"

#include <AssetDatabase/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Config/ConfigContext.h>
#include <Core/Text/NumberText.h>
#include <Core/FileRead.h>
#include <Core/ScopeExit.h>
#include <D3D11Graphics/D3D11Device.h>
#include <Launch/EntryPoint.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <ToolElements/Docking/DockWindowController.h>
#include <ToolFontSet/ToolFontSet.h>
#include <UiFramework/Lists/ListView.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Rendering/StandaloneShaderHost.h>
#include <UiWindowHost/Rendering/StandaloneUiLaneProcessor.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace {

using namespace rocks;
using namespace rocks::ui;

// UI 갤러리 창 크기다(Docs/Design/UiToolkit 16장).
// 갤러리 창 제목이다(직접 그린 제목 막대와 OS 작업 표시줄에 같이 쓴다).
constexpr StringView GalleryTitle = "Rocks UI Gallery";
constexpr uint32 GalleryWidth = 1280;
constexpr uint32 GalleryHeight = 800;
// 탭 배치 저장 파일과 형식 판이다(갤러리 탭 ID가 바뀌면 판을 올린다 — 3: Editor Parts 탭).
constexpr uint32 LayoutVersion = 4;
constexpr uint32 PreviousLayoutVersion = 3;
constexpr StringView LayoutDirectory = "Saved/UiDemo";
// 판은 파일 안에 적는다(LayoutVersion) — 이름에 판을 넣지 않는다.
constexpr StringView LayoutFile = "GalleryLayout.json";
constexpr StringView LayoutPath = "Saved/UiDemo/GalleryLayout.json";
constexpr StringView BrowserLayoutFile = "ContentBrowserLayout.json";
constexpr StringView BrowserLayoutPath = "Saved/UiDemo/ContentBrowserLayout.json";
constexpr uint32 BrowserLayoutVersion = 1;
constexpr usize LayoutFileLimit = 1024 * 1024;
constexpr StringView TabArgument = "--tab=";
// 화면 캡처 높이다(긴 탭의 아래쪽까지 보려고 — 기본 GalleryHeight).
constexpr StringView SnapshotHeightArgument = "--snapshot-height=";
constexpr StringView SnapshotAssetArgument = "--snapshot-asset=";
// 렌더 lane 작업을 게임 스레드에서 돌린다(RenderLaneMode::Inline — Thread 모드 결과와 비교용).
constexpr StringView InlineLaneArgument = "--lane=inline";
// 창마다 단계별 프레임 시간을 로그로 남긴다(Docs/Design/UiToolkit 19.5절 — 진단용).
constexpr StringView FrameStatsArgument = "--frame-stats";
constexpr uint32 MaxSnapshotHeight = 8192;

// POSIX 종료 코드는 8비트다(256 → 0 성공으로 잘린다). 갤러리 self-test 실패 번호(Docs/Design/
// UiToolkit 16.8절 — 250번대까지)는 로그에 그대로 남기고 종료 코드는 255로 자른다(31.2절).
constexpr int MaxProcessExitCode = 255;

int SelfTestExitCode(int code) noexcept {
    if (code == 0) {
        return 0;
    }

    Log::Error(LogUiDemo, "Self-test failed with code {Code}", code);
    return code > MaxProcessExitCode ? MaxProcessExitCode : code;
}

int Run(launch::ApplicationContext& context) noexcept {
    auto& allocator = context.DefaultAllocator();
    bool snapshot = false;
    uint32 snapshotHeight = GalleryHeight;
    StringView snapshotAsset = "SM_Column";
    bool selfTest = false;
    bool surfaceTest = false;
    bool inlineLane = false;
    bool frameStats = false;
    bool webImagesPriorityTest = false;
    StringView startTab;
    StringView webImageTestUrl;
    StringView webImagesGalleryTestUrl;
    for (StringView argument : context.Arguments()) {
        if (argument == "--web-images-priority-test") {
            webImagesPriorityTest = true;
        }

        if (argument == "--surface-test") {
            surfaceTest = true;
        }

        constexpr StringView webImageTestArgument = "--web-image-test=";
        if (argument.StartsWith(webImageTestArgument)) {
            webImageTestUrl =
                argument.SliceBytes(webImageTestArgument.ByteCount(),
                                    argument.ByteCount() - webImageTestArgument.ByteCount());
            if (webImageTestUrl.IsEmpty()) {
                return 2;
            }
        }

        constexpr StringView webImagesGalleryTestArgument = "--web-images-gallery-test=";
        if (argument.StartsWith(webImagesGalleryTestArgument)) {
            webImagesGalleryTestUrl = argument.SliceBytes(
                webImagesGalleryTestArgument.ByteCount(),
                argument.ByteCount() - webImagesGalleryTestArgument.ByteCount());
            if (webImagesGalleryTestUrl.IsEmpty()) {
                return 2;
            }
        }

        if (argument == "--self-test") {
            selfTest = true;
        }

        // --tab=<탭 ID>는 창을 그 탭으로 연다(사람 확인·화면 캡처용).
        if (argument.StartsWith(TabArgument)) {
            startTab = argument.SliceBytes(TabArgument.ByteCount(),
                                           argument.ByteCount() - TabArgument.ByteCount());
        }

        if (argument == "--snapshot") {
            snapshot = true;
        }

        if (argument.StartsWith(SnapshotAssetArgument)) {
            snapshotAsset =
                argument.SliceBytes(SnapshotAssetArgument.ByteCount(),
                                    argument.ByteCount() - SnapshotAssetArgument.ByteCount());
        }

        if (argument == InlineLaneArgument) {
            inlineLane = true;
        }

        if (argument == FrameStatsArgument) {
            frameStats = true;
        }

        if (argument.StartsWith(SnapshotHeightArgument)) {
            auto height = TryParseUInt32(
                argument.SliceBytes(SnapshotHeightArgument.ByteCount(),
                                    argument.ByteCount() - SnapshotHeightArgument.ByteCount()));
            if (!height || height.Value() == 0 || height.Value() > MaxSnapshotHeight) {
                Log::Error(LogUiDemo, "Invalid snapshot height: {Argument}", argument);
                return 2;
            }

            snapshotHeight = height.Value();
        }
    }

    // 창을 띄우는 실행은 모니터별 DPI를 인식한다(Docs/Design/UiToolkit 19.2절). 결정적이어야 하는
    // 시험·캡처는 배율 1로 둔다.
    auto logBuffer = SharedPtr<gallery::LogBuffer>::TryMake(allocator, allocator);
    if (!logBuffer) {
        return 2;
    }

    gallery::GalleryLogSink galleryLog(logBuffer.Value());
    LogSystem* logSystem = context.ToolLog();
    if (logSystem && !logSystem->AddSink(galleryLog)) {
        return 2;
    }

    ROCKS_ON_SCOPE_EXIT {
        if (logSystem) {
            (void)logSystem->RemoveSink(galleryLog);
        }
    };

    const bool offscreen = snapshot || selfTest || surfaceTest || !webImageTestUrl.IsEmpty() ||
                           !webImagesGalleryTestUrl.IsEmpty();
    if (!offscreen) {
        (void)platform::EnableHighDpiAwareness();
    }

    // 엔진 셰이더 호스트(셰이더 타입 등록·Development 공급자 — RenderBase 9.12절 RR11)다.
    StandaloneShaderHost shaderHost(context.Modules());
    if (!shaderHost.IsStarted() || !shaderHost.Freeze()) {
        return 2;
    }

    auto created = graphics::CreateD3D11Device(allocator, {.preferSoftware = offscreen});
    if (!created) {
        return 1;
    }

    // 장치는 렌더 lane이 소유하고 UI는 LaneUiRenderer로만 그린다(Docs/Design/UiToolkit 18.5절).
    // --lane=inline은 lane 작업을 이 스레드에서 돌린다(Thread 모드와 같은 결과인지 비교할 때).
    StandaloneUiLaneProcessor processor(allocator);
    render::RenderLane lane(allocator, *created.Value());
    render::RenderLaneConfig laneConfig;
    laneConfig.mode = inlineLane ? render::RenderLaneMode::Inline : render::RenderLaneMode::Thread;
    laneConfig.processor = &processor;
    laneConfig.pump = StandaloneUiLaneProcessor::Pump();
    if (auto started = lane.Start(laneConfig); !started) {
        Log::Error(LogUiDemo, "The render lane could not start: {Error}",
                   ErrorCodeName(started.Error()));
        return 2;
    }

    // 렌더러 자원을 쓰는 객체(아래에서 만든다)가 모두 부서진 뒤, 장치보다 먼저 lane을 닫는다.
    ROCKS_ON_SCOPE_EXIT {
        if (auto shut = lane.Shutdown(); !shut) {
            Log::Error(LogUiDemo, "The render lane did not shut down cleanly: {Error}",
                       ErrorCodeName(shut.Error()));
        }
    };
    LaneUiRenderer renderer(allocator, lane, processor.Ui());
    if (!webImageTestUrl.IsEmpty()) {
        return VerifyRemoteImagePixels(allocator, renderer, webImageTestUrl);
    }

    if (selfTest) {
        if (const int checked = RunGameHudSelfTest(allocator, renderer); checked != 0) {
            return checked;
        }

        // 선·삼각형 그리기 픽셀(Docs/Design/UiToolkit 30.6절 UV6)이다.
        if (const int lines = VerifyLinePixels(allocator, renderer); lines != 0) {
            return lines;
        }
    }

    if (surfaceTest || selfTest) {
        // 다시 만들기에 실패해도 옛 파이프라인으로 그리는지 아래 표면 검사가 이어서 본다.
        if (const int reloadChecked = VerifyShaderReload(renderer, lane); reloadChecked != 0) {
            return reloadChecked;
        }

        if (const int presentChecked = VerifyWindowPresents(allocator, renderer, lane);
            presentChecked != 0) {
            return presentChecked;
        }

        const int checked = VerifyWidgetSurfaces(allocator, renderer, lane);
        if (checked != 0 || surfaceTest) {
            return checked;
        }
    }

    // ICU 데이터(fonts)는 글꼴 backend(font 안)보다 오래 살아야 하므로 먼저 만든다. 글꼴 구성은
    // 도구 글꼴 묶음이, backend 생성(ClientOnly)은 여기서 한다(Docs/Design/RocksStrata 16.4절).
    ToolFontSet fonts(allocator);
    FontText font(allocator, renderer);
    // 글꼴 파일 실패 원인은 ToolFontSet이 Error로 남긴다.
    if (!fonts.Load()) {
        return 4;
    }

    if (auto ready = text::InitializeTextLibraries(fonts.IcuData()); !ready) {
        Log::Error(LogUiDemo, "The text libraries could not be initialized ({Error})",
                   ErrorCodeName(ready.Error()));
        return 4;
    }

    auto backend = text::CreateTextBackend({.allocator = &allocator});
    Result<void> initialized = backend ? font.Initialize(Move(backend.Value()), fonts.Spec())
                                       : Result<void>::Failure(backend.Error());
    if (!initialized) {
        Log::Error(LogUiDemo, "The gallery font could not be initialized ({Error})",
                   ErrorCodeName(initialized.Error()));
        return 4;
    }

    // 이미지·9분할·장면 견본용 절차 생성 텍스처다(UiToolkit 16.10절).
    gallery::GalleryTextures sampleTextures(renderer);
    if (!sampleTextures.Create(allocator)) {
        return 3;
    }

    // SVG 아이콘 atlas다(Docs/Design/UiToolkit 17장). 엔진 공용 아이콘과 데모 전용 아이콘을
    // 등록한다.
    VectorImageAtlas icons(allocator, renderer);
    if (auto registered = RegisterDemoIcons(icons); !registered) {
        Log::Error(LogUiDemo, "UI icons could not be registered ({Error})", registered.Error());
        return 11;
    }

    if (selfTest) {
        for (const auto* type : gallery::browser_types::Filterable) {
            if (!icons.Resolve(type->icon, 16, 16) || !icons.Resolve(type->icon, 64, 64)) {
                Log::Error(LogUiDemo, "The demo icon for {Type} could not be rendered", type->name);
                return 11;
            }
        }

        if (!icons.Resolve(gallery::browser_types::Folder.icon, 16, 16) ||
            !icons.Resolve(VectorImageKey::FromPath("UiDemo/Browser/FolderOpen"), 16, 16)) {
            Log::Error(LogUiDemo, "The demo folder icons could not be rendered");
            return 11;
        }

        if (!icons.Resolve(VectorImageKey::FromPath("Common/Image"), 38, 38) ||
            !icons.Resolve(VectorImageKey::FromPath("Common/BrokenImage"), 38, 38)) {
            Log::Error(LogUiDemo, "The web image placeholder icons could not be rendered");
            return 11;
        }
    }

    // 색 선택기 테마·최근 색이다(Docs/Design/UiToolkit 25.7절). 저장은 창을 열 때 켠다(자체
    // 시험·캡처는 사용자 파일을 바꾸지 않는다).
    DemoColorThemes colorThemes(allocator);
    colorThemes.Load();
    auto* config = context.Modules().Services().Find<config::ConfigContext>();
    image::RemoteImageService remoteService(allocator);
    image::RemoteImageOptions remoteOptions;
    remoteOptions.cacheDirectory = "Saved/UiDemo/Cache/WebImages";
    remoteOptions.maxOutputDimension = 256;
    const auto remoteReady = remoteService.Initialize(remoteOptions);
    RemoteImagePresenter remoteImages(allocator, remoteService, renderer);
    if (!remoteReady) {
        Log::Warning(LogUiDemo, "Web images are unavailable ({Error})",
                     ErrorCodeName(remoteReady.Error()));
    }

    gallery::WebImagesGalleryTestCatalog fixture(allocator);
    if (!webImagesGalleryTestUrl.IsEmpty() && !fixture.Initialize(webImagesGalleryTestUrl)) {
        return 2;
    }

    gallery::GalleryWindow gallery(allocator, font, sampleTextures, &icons, &colorThemes.Store(),
                                   logBuffer.Value(), config, &remoteImages);
    auto area =
        webImagesGalleryTestUrl.IsEmpty() ? gallery.Create() : gallery.Create(fixture.Samples());
    if (!area) {
        return 6;
    }

    // 편집기 설정(단축키·배율 잠금 — Docs/Design/UiToolkit 34.8절)이다. 자체 시험·캡처·웹 이미지
    // 시험은 사용자 파일을 읽지도 쓰지도 않는다(결과가 사용자 설정에 기대지 않는다).
    gallery::EditorPartsPage& editorParts = gallery.EditorParts();
    DemoEditorSettings editorSettings(
        allocator, editorParts.data->bindings,
        editorParts.transform ? editorParts.transform->RowValue(TransformRow::Scale) : nullptr);
    if (!offscreen) {
        editorSettings.Load();
    }

    if (!webImagesGalleryTestUrl.IsEmpty()) {
        const auto verified =
            webImagesPriorityTest
                ? gallery::VerifyWebImagesPriority(gallery, area.Value(), webImagesGalleryTestUrl)
                : gallery::VerifyWebImagesGallery(gallery, webImagesGalleryTestUrl);
        if (!verified) {
            return 1;
        }

        if (snapshot) {
            constexpr StringView tab[] = {gallery::GalleryWindow::WebImagesTab};
            return gallery::CaptureGallery(allocator, renderer, area.Value(), icons, tab,
                                           GalleryWidth, snapshotHeight)
                       ? 0
                       : 7;
        }

        return 0;
    }

    if (selfTest) {
        return SelfTestExitCode(gallery::VerifyGallery(allocator, gallery, area.Value()));
    }

    if (snapshot) {
        if (auto* browser = gallery.ContentBrowser()) {
            uint32 folder = gallery::BrowserNoItem;
            uint32 mesh = gallery::BrowserNoItem;
            for (const auto& item : browser->Model().Items()) {
                if (item.name.View() == "Showcase" && item.folder) {
                    folder = item.id;
                } else if (item.name.View() == snapshotAsset) {
                    mesh = item.id;
                }
            }

            if (folder != gallery::BrowserNoItem && mesh != gallery::BrowserNoItem) {
                browser->Navigate(folder, false);
                (void)browser->AssetView()->SetItemSelection(mesh, true);
            }
        }

        return gallery::CaptureGallery(allocator, renderer, area.Value(), icons,
                                       gallery::GalleryWindow::TopLevelTabs, GalleryWidth,
                                       snapshotHeight)
                   ? 0
                   : 7;
    }

    // 창 아이콘은 Rocks 로고다(Docs/Design/UiToolkit 19.6절). 읽지 못하면 원인을 남기고 OS 기본
    // 아이콘으로 연다.
    DemoRasterImages windowIcons(allocator, WindowIconPath, WindowIconSizes);
    if (auto loaded = windowIcons.Load(); !loaded) {
        Log::Warning(LogUiDemo, "Could not load the window icon ({Error}); using the default icon",
                     loaded.Error());
    }

    // 스포이드 커서 그림이다(25.2절). 읽지 못하면 Crosshair로 보인다.
    DemoRasterImages eyeDropperCursor(allocator, EyeDropperCursorPath, EyeDropperCursorSizes);
    if (auto loaded = eyeDropperCursor.Load(); !loaded) {
        Log::Warning(LogUiDemo,
                     "Could not load the EyeDropper cursor ({Error}); using the Crosshair cursor",
                     loaded.Error());
    }

    platform::WindowDesc desc;
    desc.title = GalleryTitle;
    desc.icons = windowIcons.Images();
    desc.width = GalleryWidth;
    desc.height = GalleryHeight;
    desc.centerInWorkArea = true;
    // 에디터처럼 OS 테두리 없이 제목 막대·창 버튼을 직접 그린다(Docs/Design/UiToolkit 9.1절 UW7b).
    desc.frame = platform::WindowFrame::Custom;
    auto window = platform::Window::Create(allocator, desc);
    // 직접 그린 테두리를 지원하지 않는 플랫폼은 OS 테두리로 연다.
    if (!window && window.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        window = platform::Window::Create(allocator, desc);
    }

    if (!window) {
        return 8;
    }

    if (auto saving = colorThemes.EnableSaving(); !saving) {
        Log::Warning(LogUiDemo, "Color theme changes will not be saved ({Error})",
                     ErrorCodeName(saving.Error()));
    }

    if (auto saving = editorSettings.EnableSaving(); !saving) {
        Log::Warning(LogUiDemo, "Editor setting changes will not be saved ({Error})",
                     ErrorCodeName(saving.Error()));
    }

    auto& files = platform::PhysicalFileSystem();
    Array<uint8> layoutBytes(allocator);
    bool exists = false;
    auto layoutRead = ReadWholeFile(files, LayoutPath, LayoutFileLimit, layoutBytes, exists);
    if (!layoutRead) {
        Log::Warning(LogUiDemo,
                     "The saved tab layout could not be read ({Error}); using the "
                     "default layout",
                     ErrorCodeName(layoutRead.Error()));
    } else if (exists) {
        // 갤러리 탭 구성이 바뀌면 판을 올리고 옛 배치는 버린다(26.13 D2 — 하위 호환 없음).
        auto restored = area.Value()->RestoreLayout(LayoutVersion, layoutBytes.View());
        if (!restored && restored.Error() == ErrorCode::Unsupported) {
            restored = area.Value()->RestoreLayout(PreviousLayoutVersion, layoutBytes.View());
        }

        if (restored && area.Value()->IsOpen(gallery::GalleryWindow::DetailsTab)) {
            restored = area.Value()->CloseTab(gallery::GalleryWindow::DetailsTab);
        }

        if (!restored) {
            Log::Warning(LogUiDemo,
                         "The saved tab layout was not restored ({Error}); using the "
                         "default layout",
                         ErrorCodeName(restored.Error()));
        }
    }

    Array<uint8> browserLayoutBytes(allocator);
    bool browserLayoutExists = false;
    auto browserLayoutRead = ReadWholeFile(files, BrowserLayoutPath, LayoutFileLimit,
                                           browserLayoutBytes, browserLayoutExists);
    if (browserLayoutRead && browserLayoutExists) {
        if (auto restored = gallery.BrowserDocking()->RestoreLayout(BrowserLayoutVersion,
                                                                    browserLayoutBytes.View());
            !restored) {
            Log::Warning(LogUiDemo, "The content browser layout could not be restored: {Error}",
                         ErrorCodeName(restored.Error()));
        }
    } else if (!browserLayoutRead) {
        Log::Warning(LogUiDemo, "The content browser layout could not be read: {Error}",
                     ErrorCodeName(browserLayoutRead.Error()));
    }

    if (!startTab.IsEmpty()) {
        if (auto activated = area.Value()->OpenTab(startTab); !activated) {
            Log::Warning(LogUiDemo,
                         "Unknown gallery tab '{Tab}' ({Error}); opening the default tab", startTab,
                         ErrorCodeName(activated.Error()));
        }
    }

    {
        UiWindowSet windows(
            allocator, renderer, gallery.Commands(), icons,
            UiWindowSet::TitleFactory::CreateLambda(
                [&allocator, &font](StringView title, const FontStyle& style) noexcept
                    -> Result<SharedPtr<TextLabel>> {
                    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
                    if (!label) {
                        return label;
                    }

                    auto shaped = font.SetText(*label.Value(), title, style);
                    return shaped ? Move(label)
                                  : Result<SharedPtr<TextLabel>>::Failure(shaped.Error());
                }));
        windows.SetFrameStats(frameStats);
        windows.SetWindowImages(windowIcons.Images(), eyeDropperCursor.Images(),
                                EyeDropperCursorHotspot);
        // 원격 이미지 완료를 유휴 중에도 반영한다(Docs/Design/UiToolkit 33.13절).
        windows.SetBackgroundUpdate(Delegate<bool()>::CreateLambda(
            [&gallery]() noexcept { return gallery.PumpRemoteImages(); }));
        // 프로젝트 설정은 독 연결 없는 독립 창이다(33.13절).
        DemoProjectSettingsWindow projectSettings(allocator, windows, gallery);
        gallery.SetProjectSettingsOpen(
            Delegate<void()>::CreateLambda([&projectSettings]() noexcept {
                if (auto opened = projectSettings.Open(); !opened) {
                    Log::Warning(LogUiDemo, "The Project Settings window could not open: {Error}",
                                 ErrorCodeName(opened.Error()));
                }
            }));
        // OS 파일 드래그는 독 영역 창만 받는다(프로젝트 설정 창 제외 — 33.13절).
        windows.SetOsFileDragHandler(UiWindowSet::OsFileDragHandler::CreateLambda(
            [&gallery, &projectSettings](UiWindow& window, platform::OsFileDragPhase phase,
                                         Vec2 position, Span<const String> paths,
                                         bool& repaint) noexcept {
                DockManager* target = ElementCast<DockManager>(window.Content().Get());
                if (!target || projectSettings.IsSettingsWindow(window)) {
                    return false;
                }

                if (phase == platform::OsFileDragPhase::Drop) {
                    const bool handled = gallery.HandleOsFileDrop(*target, position, paths);
                    (void)gallery.UpdateOsFileDrag(*target, position, false, &repaint);
                    return handled;
                }

                return gallery.UpdateOsFileDrag(
                    *target, position, phase != platform::OsFileDragPhase::Leave, &repaint);
            }));
        auto mainArea = area.Value();
        windows.SetMainMenu(UiWindowSet::MainMenuFactory::CreateLambda(
            [&gallery, mainArea](Application& app,
                                 platform::Window& owner) noexcept -> Result<SharedPtr<Element>> {
                auto bar = gallery.BuildMainMenu(app, owner, mainArea);
                if (!bar) {
                    return Result<SharedPtr<Element>>::Failure(bar.Error());
                }

                return Result<SharedPtr<Element>>::Success(bar.Value());
            }));
        auto primary = windows.Add(Move(window.Value()), mainArea, GalleryTitle);
        if (!primary) {
            Log::Error(LogUiDemo, "The gallery window could not be created: {Error}",
                       ErrorCodeName(primary.Error()));
            return 9;
        }

        // 독 탭을 창 밖으로 띄우고 창 사이로 옮긴다(Docs/Design/UiToolkit 33.6절). 집합보다 먼저
        // 부서진다(선언 순서).
        DockWindowController docks(allocator, windows);
        if (auto attached = docks.Attach(*primary.Value(), mainArea); !attached) {
            Log::Error(LogUiDemo, "The dock window controller could not attach: {Error}",
                       ErrorCodeName(attached.Error()));
            return 9;
        }

        if (auto ran = windows.Run(); !ran) {
            Log::Error(LogUiDemo, "The gallery window loop stopped: {Error}",
                       ErrorCodeName(ran.Error()));
            return 9;
        }
    }

    if (auto saved = gallery.BrowserDocking()->SaveLayout(BrowserLayoutVersion, browserLayoutBytes);
        !saved) {
        Log::Error(LogUiDemo, "The content browser layout could not be serialized: {Error}",
                   ErrorCodeName(saved.Error()));
        return 10;
    }

    if (auto written = WriteFileAtomically(files, allocator, LayoutDirectory, BrowserLayoutFile,
                                           browserLayoutBytes.View());
        !written) {
        Log::Error(LogUiDemo, "The content browser layout could not be saved: {Error}",
                   ErrorCodeName(written.Error()));
        return 10;
    }

    if (auto saved = area.Value()->SaveLayout(LayoutVersion, layoutBytes); !saved) {
        Log::Error(LogUiDemo, "The tab layout could not be serialized: {Error}",
                   ErrorCodeName(saved.Error()));
        return 10;
    }

    if (auto written =
            WriteFileAtomically(files, allocator, LayoutDirectory, LayoutFile, layoutBytes.View());
        !written) {
        Log::Error(LogUiDemo, "The tab layout could not be written to {Path}: {Error}", LayoutPath,
                   ErrorCodeName(written.Error()));
        return 10;
    }

    return 0;
}

const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription description{
        .name = "UiDemo",
        .kind = launch::ApplicationKind::EngineHost,
        .settings = {.toolLogging = launch::ToolLogging::Stderr},
        .run = &Run};
    return description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
