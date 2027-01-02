#include "AccessibilitySelfTest.h"
#include "Budget/BudgetRunner.h"
#include "DemoColorThemes.h"
#include "DemoEditorSettings.h"
#include "DemoFiles.h"
#include "DemoLog.h"
#include "DemoProjectSettingsWindow.h"
#include "DemoRasterImages.h"
#include "DemoSettingsFile.h"
#include "DemoWebBrowsers.h"
#include "Gallery/DistanceFieldTextSample.h"
#include "Gallery/GalleryCapture.h"
#include "Gallery/GalleryMaterials.h"
#include "Gallery/GallerySelfTest.h"
#include "Gallery/GalleryTextures.h"
#include "Gallery/GalleryWindow.h"
#include "Gallery/MainMenu.h"
#include "Gallery/OutputLog/OutputLogView.h"
#include "GameHud.h"
#include "BlendSpaceSelfTest.h"
#include "BoxShadowSelfTest.h"
#include "LineSelfTest.h"
#include "PaintBlendSelfTest.h"
#include "PixelCheck/PixelCheck.h"
#include "PixelCheck/PixelSandboxScenes.h"
#include "ToolFontSelfTest.h"
#include "AssetBrushSelfTest.h"
#include "UiMaterialSelfTest.h"
#include "RemoteImageSelfTest.h"
#include "RoundedImageSelfTest.h"
#include "SurfaceSelfTest.h"
#include "WebImagesGalleryTest.h"

#include <Core/AtomicFileWrite.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/FileRead.h>
#include <Core/Optional.h>
#include <Core/ScopeExit.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/String.h>
#include <D3D11Graphics/D3D11Device.h>
#include <D3D12Graphics/D3D12Device.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <EngineAssets/HostCookedTexts.h>
#include <GraphicsTypes/GraphicsBackend.h>
#include <HostConfig/HostSettings.h>
#include <RenderBase/GpuTrace.h>
#include <MetalGraphics/MetalDevice.h>
#include <VulkanGraphics/VulkanDevice.h>
#include <Launch/EntryPoint.h>
#include <Localization/TextContext.h>
#include <Localization/TextMemory.h>
#include <TextCatalog/HostTextService.h>
#include <UiWindowHost/Text/FontTextShaper.h>
#include <UiWindowHost/Text/UiFontSettings.h>
#include <UiFramework/Text/PlainLabel.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <PlatformWindow/Window.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Window/WindowChrome.h>
#include <UiFramework/Window/WindowTitleBar.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <ToolElements/Docking/DockWindowController.h>
#include <ToolFontSet/ToolFontSet.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiRemoteImage/RemoteImagePresenter.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Rendering/StandaloneShaderHost.h>
#include <UiWindowHost/Rendering/StandaloneUiLaneProcessor.h>
#include <UiWindowHost/Window/UiWindowSet.h>

#if UIDEMO_OPENGL
#include <OpenGLGraphics/OpenGLDevice.h>
#endif

namespace {

using namespace rocks;
using namespace rocks::ui;

// 개발 셰이더 공급자가 없는 빌드(Release, iOS — UiDemo.Build.cs)는 엔진 쿠킹의 셰이더 라이브러리를
// 연다(Docs/Design/IosPlatform.ko.md 7.3절).
inline constexpr bool CookedEngineShaders = UIDEMO_COOKED_SHADERS != 0;

// 엔진 쿠킹 루트(`<Engine>/Saved/Cooked/<실행 프로파일>`)의 셰이더 라이브러리를 붙인다.
bool AttachEngineCook(Allocator& allocator, StandaloneShaderHost& shaderHost) noexcept {
    char engine[4096];
    auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
    if (!found) {
        Log::Error(LogUiDemo, "The engine directory was not found for the cooked engine shaders");
        return false;
    }

    String root(allocator);
    if (auto resolved = ResolveCookedRoot(StringView(), StringView(engine, found.Value()),
                                          ResolveRuntimeProfile(StringView()), StringView(), root);
        !resolved) {
        Log::Error(LogUiDemo, "The engine cook root could not be resolved: {Error}",
                   ErrorCodeName(resolved.Error()));
        return false;
    }

    return static_cast<bool>(shaderHost.AttachCookedLibraries(allocator, root.View()));
}

// UI 갤러리 창 크기다(Docs/Design/UiToolkit 16장).
// 갤러리 창 제목이다(직접 그린 제목 막대와 OS 작업 표시줄에 같이 쓴다).
// 제품 이름이라 번역하지 않는다.
constexpr TextLiteral GalleryTitle = Invariant("Rocks UI Gallery");
constexpr uint32 GalleryWidth = 1280;
constexpr uint32 GalleryHeight = 800;
// 탭 배치 저장 파일과 형식 판이다(갤러리 탭 ID가 바뀌면 판을 올리고 옛 배치는 버린다 — 하위 호환
// 없음. 3: Editor Parts 탭, 4: Web Images·Output Log 탭, Details를 Content Browser 안 독으로,
// 5: Lists·Game UI 탭 — 39장, 6: Content Browser 탭 뺌 — 견본을 Strata Asset Browser로 옮김,
// 7: Web Browser 탭).
constexpr uint32 LayoutVersion = 7;
// 판은 파일 안에 적는다(LayoutVersion) — 이름에 판을 넣지 않는다. 파일 규칙은 DemoSettingsFile이다
// (손상 원본 보존, 읽지 못한 파일은 덮어쓰지 않음).
constexpr StringView LayoutFile = "GalleryLayout.json";
constexpr StringView CorruptLayoutFile = "GalleryLayout.corrupt.json";
// 웹 이미지 견본의 디스크 캐시 위치·디코드 결과 최대 변 길이다(견본 칸은 이보다 작다 —
// Docs/Design/UiToolkit RemoteImage 문서).
constexpr StringView WebImageCacheDirectory = "Saved/UiDemo/Cache/WebImages";
constexpr uint32 WebImageMaxDimension = 256;
// 종료 코드다(Docs/Design/UiToolkit 16.8절 — 1–11·15–17은 시작 실패 공용, 12–14는 웹 이미지 시험
// 실행 방식: 12 RemoteImagePixelsFailed, 13·14 아래).
constexpr int StartArgumentExitCode = 2;
constexpr int LayoutSaveExitCode = 10;
constexpr int WebImagesGalleryTestExitCode = 13;
constexpr int WebImagesPriorityTestExitCode = 14;
// 견본 목록 파일(Content/WebImages.json5)을 읽지 못했다(원인은 Error 로그).
constexpr int WebImageCatalogExitCode = 15;
// 갤러리 콘텐츠 쿠킹이 있는데 붙이거나 읽지 못했다(self-test — 낡은 쿠킹, Docs/Design/UiToolkit
// 41.15절 개정 22 4항).
constexpr int GalleryCookExitCode = 16;
// 실행 중 언어 서비스를 시작하지 못했다(엔진 폴더 없음·--culture= 값·catalog 문제 — 원인은 Error
// 로그, Docs/Design/Localization 8.3절).
constexpr int TextServiceExitCode = 17;
constexpr StringView TabArgument = "--tab=";
// 화면 캡처 높이다(긴 탭의 아래쪽까지 보려고 — 기본 GalleryHeight).
constexpr StringView SnapshotHeightArgument = "--snapshot-height=";
// 렌더 lane 작업을 게임 스레드에서 돌린다(RenderLaneMode::Inline — Thread 모드 결과와 비교용).
constexpr StringView InlineLaneArgument = "--lane=inline";
// 창마다 단계별 프레임 시간을 로그로 남긴다(Docs/Design/UiToolkit 19.5절 — 진단용).
constexpr StringView FrameStatsArgument = "--frame-stats";
// 픽셀 비교 장면을 그려 기준 PNG와 대조한다(Docs/Design/UiToolkit 49.4절 UO3a). 오프스크린
// 소프트웨어 장치(WARP·lavapipe)로 돈다.
constexpr StringView PixelCheckArgument = "--pixel-check";
// 숨긴 갤러리 창을 다른 스레드의 OS 접근성 클라이언트로 읽고 조작한다(Docs/Design/UiToolkit
// 53.14.7절).
constexpr StringView AccessibilityCheckArgument = "--accessibility-check";
// --pixel-check가 비교 대신 기준 PNG를 쓴다(D3D11 WARP·Thread lane에서 쓰고 눈으로 확인한다).
constexpr StringView WriteReferenceArgument = "--write-reference";
// UI 예산 측정 장면이다(Game·Editor·VirtualList — Docs/Design/UiToolkit 50.2절, 그 Widget 판
// GameWidget·EditorWidget·VirtualListWidget — 51.10절 UG6c). 창을 띄우는 하드웨어 실행이고 결과는
// Saved/UiDemo/Budget에 남는다.
constexpr StringView BudgetArgument = "--budget=";
// 경우마다 잴 프레임 수다(기본 600 — 데움 120은 따로).
constexpr StringView BudgetFramesArgument = "--budget-frames=";
constexpr uint32 MaxSnapshotHeight = 8192;
// 탭 캡처 밀도다(compact·default·comfortable — Docs/Design/UiToolkit 42.7절 UWS5).
constexpr StringView DensityArgument = "--density=";
// 장치 backend 선택이다(`--graphics=Vulkan` 등 — graphics::BackendName 철자, Rocks Strata와 같다.
// Docs/Design/UiToolkit 45.7절 SH-F4d). 없으면 Metal → D3D11 순서다.
constexpr StringView GraphicsArgument = "--graphics=";
// OpenGL backend를 링크했는지다(Windows Release는 뺀다 — UiDemo.Build.cs).
constexpr bool OpenGlLinked = UIDEMO_OPENGL != 0;

// POSIX 종료 코드는 8비트다(256 → 0 성공으로 잘린다). 갤러리 self-test 실패 번호(Docs/Design/
// UiToolkit 16.8절 — 250번대까지)는 로그에 그대로 남기고 종료 코드는 255로 자른다(31.2절).
constexpr int MaxProcessExitCode = 255;

// 엔진 디렉터리 경로 버퍼 크기다(TextService 루트 — FindEngineDirectory).
constexpr usize DemoEngineDirectoryBytes = 4096;

// 스냅샷용 직접 그린 창 테두리다(제목 막대 + content — 모달 창처럼 최소화·최대화 단추 없음). 실제
// 창의 UiWindowSet::AttachChrome과 같은 부품·스타일이다(Docs/Design/UiToolkit 19.6절 — 아이콘 칸
// 확인). 제목은 실제 창처럼 shaper로 묶은 레이블이다(언어를 따른다 — Localization 8.5절 LZ3k3a).
Result<SharedPtr<Element>> MakeSnapshotChrome(Allocator& allocator,
                                              const SharedPtr<TextShaper>& shaper,
                                              const SharedPtr<Element>& content,
                                              const Text& title) noexcept {
    auto bar = SharedPtr<WindowTitleBar>::TryMake(allocator, allocator);
    auto chrome = SharedPtr<WindowChrome>::TryMake(allocator, allocator);
    auto label = MakeStyledLabel(allocator, shaper, title, DefaultWindowStyle().title.font);
    if (!bar || !chrome) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

    Result<void> built = bar.Value()->Construct(
        {.title = label.Value(), .canMinimize = false, .canMaximize = false});
    if (built) {
        built = chrome.Value()->Construct({.titleBar = bar.Value(), .content = content});
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(chrome.Value());
}

int SelfTestExitCode(int code) noexcept {
    if (code == 0) {
        return 0;
    }

    Log::Error(LogUiDemo, "Self-test failed with code {Code}", code);
    return code > MaxProcessExitCode ? MaxProcessExitCode : code;
}

// 실행 중 언어를 고르는 TextService를 만든다(Docs/Design/Localization 8.3절 "호스트 연결").
// UiDemo는 설정 문맥이 없어 명령줄(--culture=)·OS만 쓰고, 사람 없는 실행(self-test·snapshot 등)은
// 화면이 기계의 OS 언어에 따라 달라지지 않게 OS 목록도 쓰지 않는다. 엔진 디렉터리를 찾지 못하거나
// 만들 수 없으면 Error 로그와 그 오류다. 엔진 쿠킹이 묶은 문구를 함께 준다 — Release와 원본 없이
// 묶은 개발 빌드(iOS)는 쿠킹한 문구를 읽는다(7.6절 "LZ5b2c3 구현 규칙").
Result<UniquePtr<TextService>> StartDemoTextService(Span<const StringView> arguments,
                                                    bool unattended) noexcept {
    char engine[DemoEngineDirectoryBytes];
    auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
    if (!found) {
        Log::Error(LogUiDemo, "The engine directory was not found for the text service ({Error})",
                   ErrorCodeName(found.Error()));
        return Result<UniquePtr<TextService>>::Failure(found.Error());
    }

    HostTextServiceDesc desc;
    desc.engineDir = StringView(engine, found.Value());
    desc.arguments = arguments;
    desc.useOsLanguages = !unattended;
    String cookedRoot(TextAllocator());
    if (auto resolved =
            ResolveCookedRoot(StringView(), desc.engineDir, ResolveRuntimeProfile(StringView()),
                              StringView(), cookedRoot);
        !resolved) {
        Log::Error(LogUiDemo, "The engine cook root could not be resolved: {Error}",
                   ErrorCodeName(resolved.Error()));
        return Result<UniquePtr<TextService>>::Failure(resolved.Error());
    }

    // 실패는 Open이 로그로 남겼다(쿠킹한 문구 없이 시작한다).
    HostCookedTexts cookedTexts;
    (void)cookedTexts.Open(cookedRoot.View());
    desc.cookedTexts = cookedTexts.Files();
    // 실패 원인은 StartHostTextService가 Error로 남겼다.
    return StartHostTextService(desc);
}

// backend 하나로 장치를 만든다(Docs/Design/UiToolkit 45.7절 SH-F4d). 이 실행 파일에 링크하지 않은
// backend(Windows Release의 OpenGL — UiDemo.Build.cs)와 이 플랫폼에 없는 backend는 Unsupported다.
Result<UniquePtr<graphics::Device>>
CreateDemoDevice(Allocator& allocator, graphics::Backend backend, const graphics::DeviceDesc& desc,
                 graphics::DeviceCreateReport& report) noexcept {
    switch (backend) {
    case graphics::Backend::D3D12:
        return graphics::CreateD3D12Device(allocator, desc, &report);
    case graphics::Backend::D3D11:
        return graphics::CreateD3D11Device(allocator, desc, &report);
    case graphics::Backend::Vulkan:
        return graphics::CreateVulkanDevice(allocator, desc, &report);
    case graphics::Backend::Metal:
        return graphics::CreateMetalDevice(allocator, desc, &report);
    case graphics::Backend::OpenGL:
#if UIDEMO_OPENGL
        return graphics::CreateOpenGLDevice(allocator, desc, &report);
#else
        break;
#endif
    }

    return Result<UniquePtr<graphics::Device>>::Failure(ErrorCode::Unsupported);
}

// 데모 장치를 만든다. backend를 고르지 않았으면 Metal, 그다음 D3D11이다(이 호스트에 없는 Metal은
// Unsupported로 넘어간다 — 기준 스냅샷과 self-test 기준 화소가 D3D11 값이다). 실패하면 backend와
// 생성 보고를 Error로 남긴다.
Result<UniquePtr<graphics::Device>> CreateGalleryDevice(Allocator& allocator,
                                                        Optional<graphics::Backend> chosen,
                                                        bool offscreen) noexcept {
    // 오프스크린 실행(스냅샷·self-test)은 소프트웨어 장치를 고른다(WARP·lavapipe — OpenGL은
    // 무시한다). Metal에는 소프트웨어 장치가 없어 고르지 않는다.
    const auto descFor = [offscreen](graphics::Backend backend) noexcept {
        return graphics::DeviceDesc{.preferSoftware =
                                        offscreen && backend != graphics::Backend::Metal};
    };

    graphics::DeviceCreateReport report;
    graphics::Backend backend = chosen ? *chosen : graphics::Backend::Metal;
    if (offscreen && backend == graphics::Backend::OpenGL) {
        Log::Info(LogUiDemo,
                  "OpenGL has no software device; this offscreen run uses the hardware device");
    }

    auto created = CreateDemoDevice(allocator, backend, descFor(backend), report);
    if (!chosen && !created && created.Error() == ErrorCode::Unsupported) {
        report = {};
        backend = graphics::Backend::D3D11;
        created = CreateDemoDevice(allocator, backend, descFor(backend), report);
    }

    // 고른 backend가 이 플랫폼에 없으면(Windows의 Metal 등) 생성 보고가 비어 있어 따로 알린다.
    // 오프스크린 Vulkan은 CPU 장치가 없을 때도 Unsupported다(Mac MoltenVK — 45.7절 결정 4).
    if (chosen && !created && created.Error() == ErrorCode::Unsupported) {
        const StringView reason =
            offscreen ? StringView(" or has no software device for this offscreen run")
                      : StringView();
        Log::Error(LogUiDemo,
                   "The {Backend} graphics backend is not available on this platform{Reason} "
                   "({Detail})",
                   StringView(graphics::BackendName(backend)), reason, StringView(report.detail));
        return created;
    }

    if (!created) {
        Log::Error(LogUiDemo,
                   "The {Backend} graphics device could not be created at {Stage}: {Error} "
                   "({Detail})",
                   StringView(graphics::BackendName(backend)), StringView(report.stage),
                   ErrorCodeName(created.Error()), StringView(report.detail));
    }

    return created;
}

int Run(launch::ApplicationContext& context) noexcept {
    auto& allocator = context.DefaultAllocator();
    bool snapshot = false;
    uint32 snapshotHeight = GalleryHeight;
    bool selfTest = false;
    bool surfaceTest = false;
    bool inlineLane = false;
    bool frameStats = false;
    bool pixelCheck = false;
    bool writeReference = false;
    bool accessibilityCheck = false;
    bool webImagesPriorityTest = false;
    StringView budgetScene;
    uint32 budgetFrames = budget::BudgetDefaultFrames;
    StringView startTab;
    StringView galleryContent;
    StringView webImageTestUrl;
    StringView webImagesGalleryTestUrl;
    Optional<StyleDensity> density;
    Optional<graphics::Backend> graphicsBackend;
    for (StringView argument : context.Arguments()) {
        // Strata처럼 첫 --graphics=만 읽는다. 이 실행 파일에 링크하지 않은 OpenGL은 모르는 이름과
        // 같이 거부한다(Strata의 "unavailable").
        if (argument.StartsWith(GraphicsArgument) && !graphicsBackend) {
            const StringView name = argument.SliceBytes(
                GraphicsArgument.ByteCount(), argument.ByteCount() - GraphicsArgument.ByteCount());
            auto parsed = graphics::ParseBackendName(name);
            if (!parsed || (!OpenGlLinked && parsed.Value() == graphics::Backend::OpenGL)) {
                Log::Error(LogUiDemo, "Unknown or unavailable graphics backend '{Backend}'", name);
                return StartArgumentExitCode;
            }

            graphicsBackend = parsed.Value();
        }

        if (argument.StartsWith(DensityArgument)) {
            const StringView value = argument.SliceBytes(
                DensityArgument.ByteCount(), argument.ByteCount() - DensityArgument.ByteCount());
            if (value == "compact") {
                density = StyleDensity::Compact;
            } else if (value == "default") {
                density = StyleDensity::Default;
            } else if (value == "comfortable") {
                density = StyleDensity::Comfortable;
            } else {
                Log::Error(LogUiDemo, "Invalid density: {Argument}", argument);
                return StartArgumentExitCode;
            }
        }

        if (argument == "--web-images-priority-test") {
            webImagesPriorityTest = true;
        }

        if (argument == "--surface-test") {
            surfaceTest = true;
        }

        // 갤러리 콘텐츠 쿠킹 루트다(없으면 Programs/UiDemo/GalleryContent/Saved/Cooked/<프로파일>).
        constexpr StringView galleryContentArgument = "--gallery-content=";
        if (argument.StartsWith(galleryContentArgument)) {
            galleryContent =
                argument.SliceBytes(galleryContentArgument.ByteCount(),
                                    argument.ByteCount() - galleryContentArgument.ByteCount());
        }

        constexpr StringView webImageTestArgument = "--web-image-test=";
        if (argument.StartsWith(webImageTestArgument)) {
            webImageTestUrl =
                argument.SliceBytes(webImageTestArgument.ByteCount(),
                                    argument.ByteCount() - webImageTestArgument.ByteCount());
            if (webImageTestUrl.IsEmpty()) {
                Log::Error(LogUiDemo, "--web-image-test needs a URL");
                return StartArgumentExitCode;
            }
        }

        constexpr StringView webImagesGalleryTestArgument = "--web-images-gallery-test=";
        if (argument.StartsWith(webImagesGalleryTestArgument)) {
            webImagesGalleryTestUrl = argument.SliceBytes(
                webImagesGalleryTestArgument.ByteCount(),
                argument.ByteCount() - webImagesGalleryTestArgument.ByteCount());
            if (webImagesGalleryTestUrl.IsEmpty()) {
                Log::Error(LogUiDemo, "--web-images-gallery-test needs a URL");
                return StartArgumentExitCode;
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

        if (argument == InlineLaneArgument) {
            inlineLane = true;
        }

        if (argument == FrameStatsArgument) {
            frameStats = true;
        }

        if (argument == PixelCheckArgument) {
            pixelCheck = true;
        }

        if (argument == AccessibilityCheckArgument) {
            accessibilityCheck = true;
        }

        if (argument == WriteReferenceArgument) {
            writeReference = true;
        }

        if (argument.StartsWith(BudgetArgument)) {
            budgetScene = argument.SliceBytes(BudgetArgument.ByteCount(),
                                              argument.ByteCount() - BudgetArgument.ByteCount());
        }

        if (argument.StartsWith(BudgetFramesArgument)) {
            auto frames = TryParseUInt32(
                argument.SliceBytes(BudgetFramesArgument.ByteCount(),
                                    argument.ByteCount() - BudgetFramesArgument.ByteCount()));
            if (!frames || frames.Value() == 0) {
                Log::Error(LogUiDemo, "Invalid budget frame count: {Argument}", argument);
                return StartArgumentExitCode;
            }

            budgetFrames = frames.Value();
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

    // 공급자를 걸지 않은 창이 쓰는 프로세스 기본 해석 문맥 공급자다(Docs/Design/Localization 8.3절
    // "호스트 연결"·9.2b절). 범위는 서비스보다 먼저 닫힌다.
    if (writeReference && !pixelCheck) {
        Log::Error(LogUiDemo, "--write-reference needs --pixel-check");
        return StartArgumentExitCode;
    }

    const bool unattended = selfTest || snapshot || surfaceTest || pixelCheck ||
                            accessibilityCheck || !budgetScene.IsEmpty() || webImagesPriorityTest ||
                            !webImageTestUrl.IsEmpty() || !webImagesGalleryTestUrl.IsEmpty();
    auto textService = StartDemoTextService(context.Arguments(), unattended);
    if (!textService) {
        return TextServiceExitCode;
    }

    const TextContextProviderScope textInstalled(textService.Value().Get());

    // 창을 띄우는 실행은 모니터별 DPI를 인식한다(Docs/Design/UiToolkit 19.2절). 결정적이어야 하는
    // 시험·캡처는 배율 1로 둔다.
    // Output Log 탭이 읽는 최근 로그 고리다(Docs/Design/UiToolkit 37.4절 — Core RingLogSink).
    auto logSink = RingLogSink::Create(allocator, gallery::GalleryOutputLogCapacity);
    if (!logSink) {
        Log::Error(LogUiDemo, "The Output Log sink could not be created ({Error})",
                   ErrorCodeName(logSink.Error()));
        return StartArgumentExitCode;
    }

    RingLogSink& galleryLog = *logSink.Value();
    LogSystem* logSystem = context.ToolLog();
    if (logSystem) {
        if (auto added = logSystem->AddSink(galleryLog); !added) {
            Log::Error(LogUiDemo, "The Output Log sink could not be registered ({Error})",
                       ErrorCodeName(added.Error()));
            return StartArgumentExitCode;
        }
    }

    ROCKS_ON_SCOPE_EXIT {
        if (logSystem) {
            (void)logSystem->RemoveSink(galleryLog);
        }
    };

    const bool offscreen = snapshot || selfTest || surfaceTest || pixelCheck ||
                           accessibilityCheck || !webImageTestUrl.IsEmpty() ||
                           !webImagesGalleryTestUrl.IsEmpty();
    if (!offscreen) {
        (void)platform::EnableHighDpiAwareness();
    }

    // 엔진 셰이더 호스트(셰이더 타입 등록·Development 공급자 — RenderBase 9.12절 RR11)다.
    // 엔진 모듈 묶음은 아래 셰이더 호스트가 시작하고 내린다.
    const DemoBrowserEngines browserEngines(context.Modules().Services());
    StandaloneShaderHost shaderHost(context.Modules());
    if (!shaderHost.IsStarted() || !shaderHost.Freeze()) {
        return 2;
    }

    if (CookedEngineShaders && !AttachEngineCook(allocator, shaderHost)) {
        return 2;
    }

    // 갤러리 콘텐츠 쿠킹의 셰이더(엔진·Project 집합)를 붙인다(Docs/Design/UiToolkit 41.15절 b7a).
    // Release는 엔진 쿠킹만 쓰고 갤러리 머티리얼이 없다. 쿠킹이 있는데 붙이지 못하면 self-test는
    // 실패하고 창 실행은 머티리얼 없이 간다(원인은 Error).
    String galleryRoot(allocator);
    bool galleryCook = !CookedEngineShaders &&
                       gallery::GalleryMaterials::FindCookedRoot(galleryContent, galleryRoot);
    if (galleryCook) {
        if (auto attached = shaderHost.AttachCookedLibraries(allocator, galleryRoot.View());
            !attached) {
            Log::Error(LogUiDemo,
                       "The gallery content cook could not attach its shader libraries ({Error}); "
                       "re-cook Programs/UiDemo/GalleryContent",
                       ErrorCodeName(attached.Error()));
            if (selfTest) {
                return GalleryCookExitCode;
            }

            galleryCook = false;
        }
    } else if (!galleryContent.IsEmpty()) {
        Log::Error(LogUiDemo, "--gallery-content has no cooked manifest");
        return StartArgumentExitCode;
    }

    // macOS는 Metal, 그 밖은 D3D11이다(--graphics=로 고르면 그 backend 하나).
    auto created = CreateGalleryDevice(allocator, graphicsBackend, offscreen);
    if (!created) {
        return 1;
    }

    // 장치는 렌더 lane이 소유하고 UI는 LaneUiRenderer로만 그린다(Docs/Design/UiToolkit 18.5절).
    // --lane=inline은 lane 작업을 이 스레드에서 돌린다(Thread 모드와 같은 결과인지 비교할 때).
    // 예산 측정의 GPU 장부다(Docs/Design/UiToolkit 50.2절 "GPU 측정"). lane보다 먼저 만들어 lane
    // 종료 뒤·장치보다 먼저 부순다. --budget일 때만 lane 시작 전에 UI 렌더러에 넣는다(lane이 도는
    // 동안 바꾸지 않는다).
    render::GpuTrace budgetGpu(allocator, budget::BudgetGpuTraceSettings());
    StandaloneUiLaneProcessor processor(allocator);
    if (!budgetScene.IsEmpty()) {
        processor.Ui().SetGpuTrace(&budgetGpu);
    }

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
    // 셰이더 캐시가 비었으면 시작 작업이 오래 컴파일한다. 표지를 기다리는 곳의 대기 상한에 걸리지
    // 않게 먼저 끝까지 기다린다.
    if (auto ready = lane.WaitReady(); !ready) {
        Log::Error(LogUiDemo, "The render lane did not start: {Error}",
                   ErrorCodeName(ready.Error()));
        return 2;
    }

    LaneUiRenderer renderer(allocator, lane, processor.Ui());
    // 갤러리 UI 머티리얼이다(렌더러보다 짧고 갤러리 창보다 길다 — 41.15절 개정 22 4항).
    gallery::GalleryMaterials galleryMaterials(allocator);
    if (galleryCook) {
        if (auto loaded = galleryMaterials.Load(context.Modules(), galleryRoot.View(), renderer,
                                                lane, *created.Value());
            !loaded && selfTest) {
            return GalleryCookExitCode;
        }
    }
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

        // 감마·선형 혼합 공간(Docs/Design/UiToolkit 53.8절 7항)이다.
        if (const int blended = VerifyBlendSpaces(allocator, renderer); blended != 0) {
            return SelfTestExitCode(blended);
        }

        // 섞는 방법 여섯(Docs/Design/ScreenCanvas 5.3절)이다.
        if (const int blends = VerifyPaintBlendPixels(allocator, renderer); blends != 0) {
            return SelfTestExitCode(blends);
        }

        // 상자 그림자 픽셀(Docs/Design/UiToolkit 45.3절 9항)이다.
        if (const int shadows = VerifyBoxShadowPixels(allocator, renderer); shadows != 0) {
            return shadows;
        }

        // 텍스처를 곱한 둥근 상자 픽셀(Docs/Design/UiToolkit 9장 UW3a)이다.
        if (const int pictures = VerifyRoundedImagePixels(allocator, renderer); pictures != 0) {
            return SelfTestExitCode(pictures);
        }

        // 모양 그림자 픽셀(45.6절 11항)이다.
        if (const int shapes = VerifyContentShadowPixels(allocator, renderer); shapes != 0) {
            return shapes;
        }

        // 갤러리 UI 머티리얼 픽셀·렌더러 진단(Docs/Design/UiToolkit 41.15절 b7b1 5항·b7b2 4항)이다.
        // 쿠킹이 없으면 코드 desc의 대체 경로(b7b2 5항)를 본다.
        const int materialChecked =
            galleryMaterials.IsLoaded()
                ? VerifyUiMaterialPixels(allocator, renderer, galleryMaterials, logSystem)
                : VerifyUiMaterialFallback(allocator, renderer, logSystem);
        if (materialChecked != 0) {
            return materialChecked;
        }

        // 에셋 brush(Docs/Design/UiToolkit 41.16절 10항)다. 쿠킹이 없으면 해석기 없음 경로를 본다.
        if (const int assetChecked =
                VerifyAssetBrushes(allocator, renderer, galleryMaterials, logSystem);
            assetChecked != 0) {
            return assetChecked;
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

        if (const int blurChecked = VerifyBlurQuality(allocator, renderer); blurChecked != 0) {
            return blurChecked;
        }

        if (const int glassChecked = VerifyGlassQuality(allocator, renderer); glassChecked != 0) {
            return glassChecked;
        }

        if (const int groupChecked = VerifyGlassGroup(allocator, renderer); groupChecked != 0) {
            return groupChecked;
        }

        if (const int fieldChecked = VerifyGlassField(allocator, renderer); fieldChecked != 0) {
            return fieldChecked;
        }

        const int checked = VerifyWidgetSurfaces(allocator, renderer);
        if (checked != 0 || surfaceTest) {
            return checked;
        }
    }

    // 글꼴 구성은 도구 글꼴 묶음이, backend 생성(ClientOnly)은 여기서 한다(Docs/Design/RocksStrata
    // 16.4절).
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
    if (initialized) {
        // 도구 글꼴 파일의 오류를 시작할 때 안다.
        initialized = font.OpenAllFaces();
    }

    if (!initialized) {
        Log::Error(LogUiDemo, "The gallery font could not be initialized ({Error})",
                   ErrorCodeName(initialized.Error()));
        return 4;
    }

    // 도구 글꼴 조합(CJK 대체 — Docs/Design/UiToolkit 33.14절)이다.
    if (selfTest) {
        if (const int fallback = VerifyToolFontFallback(allocator, fonts); fallback != 0) {
            return SelfTestExitCode(fallback);
        }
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

    // 픽셀 비교(UV6 — Docs/Design/UiToolkit 49.4절 UO3a)는 글꼴·아이콘만 쓰고 갤러리를 만들지
    // 않는다.
    if (pixelCheck) {
        // adapter 이름은 장치가 사는 동안 유효하다.
        const graphics::DeviceInfo device = created.Value()->Info();
        // 같은 쿠킹의 Sandbox 화면 장면(PixelSandboxScenes.h)이다. 쿠킹 없음·읽기 오류(낡은 쿠킹 —
        // 로드가 원인 Error를 남긴다)는 RunPixelCheck가 그 장면만 판정하고 다른 장면은 그대로 본다.
        // 할당 실패만 바로 끝낸다.
        SandboxPixelSource sandbox(allocator);
        auto sandboxLoaded = sandbox.Load(context.Modules(), font);
        if (!sandboxLoaded && sandboxLoaded.Error() == ErrorCode::OutOfMemory) {
            return PixelCheckFailedExitCode;
        }

        const PixelCheckOptions options{
            .writeReference = writeReference,
            .backend = StringView(graphics::BackendName(device.backend)),
            .software = device.software,
            .adapter = device.adapterName,
            .lane = inlineLane ? PixelCheckInlineLane : PixelCheckThreadLane,
            .cookedScenes = sandbox.Scenes(),
            .cookRoot = sandbox.CookRoot()};
        return RunPixelCheck(allocator, renderer, icons, font, fonts.Spec(), options);
    }

    // UI 예산 측정(Docs/Design/UiToolkit 50.2절)도 글꼴·아이콘만 쓰고 갤러리를 만들지 않는다. 창을
    // 띄우는 실행이라 위에서 DPI 인식을 켰다.
    if (!budgetScene.IsEmpty()) {
        const graphics::DeviceInfo device = created.Value()->Info();
        const budget::BudgetRunDesc desc{.allocator = allocator,
                                         .renderer = renderer,
                                         .laneRenderer = processor.Ui(),
                                         .lane = lane,
                                         .gpu = budgetGpu,
                                         .device = device,
                                         .icons = icons,
                                         .font = font,
                                         .scene = budgetScene,
                                         .frames = budgetFrames,
                                         .inlineLane = inlineLane};
        return budget::RunUiBudget(desc);
    }

    if (selfTest) {
        if (!icons.Resolve(VectorImageKey::FromPath("UiDemo/Level"), 64, 64)) {
            Log::Error(LogUiDemo, "The demo map icon could not be rendered");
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
    // 접근성 확인은 사용자 파일을 읽지도 않는다. 결과가 저장된 색에 따라 달라지지 않는다.
    if (!accessibilityCheck) {
        colorThemes.Load();
    }

    auto* config = context.Modules().Services().Find<config::ConfigContext>();
    image::RemoteImageService remoteService(allocator);
    image::RemoteImageOptions remoteOptions;
    remoteOptions.cacheDirectory = WebImageCacheDirectory;
    remoteOptions.maxOutputDimension = WebImageMaxDimension;
    // 전송·디코드가 끝나면 창 메시지 대기를 깨운다(유휴 중에도 결과를 바로 반영 — 33.13절).
    const auto remoteReady = remoteService.Initialize(
        remoteOptions,
        Delegate<void()>::CreateLambda([]() noexcept { platform::WakeMessageWait(); }));
    RemoteImagePresenter remoteImages(allocator, remoteService, renderer);
    if (!remoteReady) {
        Log::Warning(LogUiDemo, "Web images are unavailable ({Error})",
                     ErrorCodeName(remoteReady.Error()));
    }

    gallery::WebImagesGalleryTestCatalog fixture(allocator);
    if (!webImagesGalleryTestUrl.IsEmpty()) {
        if (auto initialized = fixture.Initialize(webImagesGalleryTestUrl); !initialized) {
            Log::Error(LogUiDemo, "The web image gallery fixture could not be built ({Error})",
                       ErrorCodeName(initialized.Error()));
            return StartArgumentExitCode;
        }
    }

    // Web Images 탭 견본 목록이다(Content/WebImages.json5 — 갤러리보다 오래 산다). 웹 이미지
    // 시험은 시험 서버 견본을 쓴다.
    gallery::WebImageCatalog webImageCatalog(allocator);
    if (webImagesGalleryTestUrl.IsEmpty()) {
        if (auto loaded = webImageCatalog.Load(); !loaded) {
            return WebImageCatalogExitCode;
        }
    }

    // Text 탭의 글꼴 에셋 견본이 쓰는 소스다(Docs/Design/Font 14.7절). 갤러리 창이 부서진 뒤 뗀다.
    if (galleryMaterials.IsLoaded()) {
        if (auto attached = galleryMaterials.AttachFonts(font); !attached) {
            Log::Error(LogUiDemo, "The gallery font assets could not be attached ({Error})",
                       ErrorCodeName(attached.Error()));
            return 6;
        }
    }

    ROCKS_ON_SCOPE_EXIT {
        galleryMaterials.DetachFonts();
    };
    gallery::GalleryWindow gallery(allocator, font, sampleTextures, &icons, &colorThemes.Store(),
                                   logSink.Value(), config, &remoteImages,
                                   galleryMaterials.IsLoaded() ? &galleryMaterials : nullptr);
    auto area = gallery.Create(webImagesGalleryTestUrl.IsEmpty() ? webImageCatalog.Samples()
                                                                 : fixture.Samples());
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
                ? gallery::VerifyWebImagesPriority(allocator, gallery, area.Value(),
                                                   webImagesGalleryTestUrl)
                : gallery::VerifyWebImagesGallery(gallery, webImagesGalleryTestUrl);
        if (!verified) {
            // 실패한 단계는 시험이 Error로 남겼다.
            return webImagesPriorityTest ? WebImagesPriorityTestExitCode
                                         : WebImagesGalleryTestExitCode;
        }

        if (snapshot) {
            constexpr StringView tab[] = {gallery::GalleryWindow::WebImagesTab};
            return gallery::CaptureGallery(allocator, renderer, area.Value(), icons, font, tab,
                                           GalleryWidth, snapshotHeight, {},
                                           galleryMaterials.IsLoaded() ? &galleryMaterials
                                                                       : nullptr)
                       ? 0
                       : 7;
        }

        return 0;
    }

    if (selfTest) {
        if (density) {
            Log::Warning(LogUiDemo, "--density= is ignored by the self-test (it checks every "
                                    "density itself)");
        }

        return SelfTestExitCode(gallery::VerifyGallery(
            allocator, gallery, area.Value(),
            galleryMaterials.IsLoaded() ? &galleryMaterials : nullptr, icons));
    }

    if (snapshot) {
        SharedPtr<StyleRegistry> densityStyles;
        if (density) {
            auto made = CreateStandardStyleRegistry(allocator, DensityStyleMetrics(*density));
            if (!made) {
                Log::Error(LogUiDemo, "The density style registry could not be made: {Error}",
                           ErrorCodeName(made.Error()));
                return 7;
            }

            densityStyles = made.Value();
            gallery.Context().density = *density;
        }

        if (auto captured = gallery::CaptureGallery(
                allocator, renderer, area.Value(), icons, font,
                gallery::GalleryWindow::TopLevelTabs, GalleryWidth, snapshotHeight, densityStyles,
                galleryMaterials.IsLoaded() ? &galleryMaterials : nullptr);
            !captured) {
            Log::Error(LogUiDemo, "The gallery snapshot failed: {Error}",
                       ErrorCodeName(captured.Error()));
            return 7;
        }

        // 알림 장면(41.2절 — Editor Parts 탭 위 Info·Pending·Details 알림)을 찍는다.
        auto notificationLayer = gallery.MakeNotificationList();
        if (!notificationLayer) {
            Log::Error(LogUiDemo, "The snapshot notification list could not be made: {Error}",
                       ErrorCodeName(notificationLayer.Error()));
            return 7;
        }

        gallery::NotificationsSample* notes = gallery.EditorParts().notifications.Get();
        if (auto captured = gallery::CaptureNotifications(
                allocator, renderer, area.Value(), icons, font,
                gallery::GalleryWindow::EditorPartsTab, notificationLayer.Value(),
                Delegate<void()>::CreateLambda([notes]() noexcept {
                    if (notes) {
                        notes->ShowSnapshotSet();
                    }
                }),
                GalleryWidth, snapshotHeight);
            !captured) {
            Log::Error(LogUiDemo, "The notification snapshot failed: {Error}",
                       ErrorCodeName(captured.Error()));
            return 7;
        }

        // 키 보기 장면(Docs/Design/Localization 7.8절 — Widgets 탭 레이블 위 Ctrl+Alt+K 툴팁)을
        // 찍는다(Gallery-TextKeyViewer.ppm).
        if constexpr (!IsReleaseBuild) {
            auto keyShaper = gallery.MakeTextShaper();
            auto captured = keyShaper
                                ? gallery::CaptureTextKeyViewer(
                                      allocator, renderer, area.Value(), icons, font,
                                      Span<const StringView>(gallery::GalleryWindow::TopLevelTabs),
                                      keyShaper.Value(), GalleryWidth, snapshotHeight)
                                : Result<void>::Failure(keyShaper.Error());
            if (!captured) {
                Log::Error(LogUiDemo, "The text key viewer snapshot failed: {Error}",
                           ErrorCodeName(captured.Error()));
                return 7;
            }
        }

        // 대화상자(41.3절 a3b — 모달 창 내용, 내용에 맞춘 크기)를
        // 찍는다(Gallery-Dialog-<이름>.ppm).
        if (gallery::DialogsSample* dialogs = gallery.EditorParts().dialogs.Get()) {
            usize index = 0;
            for (gallery::DialogsSnapshot which : gallery::DialogsSnapshots) {
                const StringView snapshot = gallery::DialogsSnapshotNames[index++];
                auto dialog = dialogs->MakeSnapshotDialog(which);
                auto name = dialog ? TryFormat(allocator, "Gallery-Dialog-{}.ppm", snapshot)
                                   : Result<String>::Failure(dialog.Error());
                auto captured = name ? gallery::CaptureElement(allocator, renderer, dialog.Value(),
                                                               icons, font, name.Value().View())
                                     : Result<void>::Failure(name.Error());
                if (!captured) {
                    Log::Error(LogUiDemo, "The {Dialog} dialog snapshot failed: {Error}", snapshot,
                               ErrorCodeName(captured.Error()));
                    return 7;
                }
            }

            // 직접 그린 창 테두리(제목 막대 — 앱 아이콘·제목·닫기)도 찍는다
            // (Gallery-Window-Message.ppm — 19.6절 아이콘 칸 여백 확인).
            auto dialog = dialogs->MakeSnapshotDialog(gallery::DialogsSnapshots[0]);
            if (!dialog) {
                Log::Error(LogUiDemo, "The window chrome snapshot dialog failed: {Error}",
                           ErrorCodeName(dialog.Error()));
                return 7;
            }

            auto titleShaper = gallery.MakeTextShaper();
            if (!titleShaper) {
                Log::Error(LogUiDemo, "The window chrome snapshot text shaper failed: {Error}",
                           ErrorCodeName(titleShaper.Error()));
                return 7;
            }

            auto chrome = MakeSnapshotChrome(allocator, titleShaper.Value(), dialog.Value(),
                                             gallery::DialogsMessageTitle);
            if (!chrome) {
                Log::Error(LogUiDemo, "The window chrome snapshot could not be built: {Error}",
                           ErrorCodeName(chrome.Error()));
                return 7;
            }

            auto captured = gallery::CaptureElement(allocator, renderer, chrome.Value(), icons,
                                                    font, "Gallery-Window-Message.ppm");
            if (!captured) {
                Log::Error(LogUiDemo, "The window chrome snapshot failed: {Error}",
                           ErrorCodeName(captured.Error()));
                return 7;
            }
        }

        // 거리장 글자 견본(견본 글꼴 — Docs/Design/UiToolkit 49.2절 UO1b4)을
        // 찍는다(Gallery-DistanceFieldText.ppm).
        if (auto captured =
                gallery::CaptureDistanceFieldText(allocator, renderer, icons, fonts.Spec());
            !captured) {
            Log::Error(LogUiDemo, "The distance field text snapshot failed: {Error}",
                       ErrorCodeName(captured.Error()));
            return 7;
        }

        // 프로젝트 설정 창(독립 창 — 16.11절)도 찍는다(Gallery-Project Settings.ppm).
        auto settings = gallery.CreateProjectSettings();
        if (!settings) {
            Log::Error(LogUiDemo, "The Project Settings window could not be created: {Error}",
                       ErrorCodeName(settings.Error()));
            return 7;
        }

        constexpr StringView settingsTab[] = {gallery::GalleryWindow::ProjectSettingsTab};
        if (auto captured =
                gallery::CaptureGallery(allocator, renderer, settings.Value(), icons, font,
                                        settingsTab, GalleryWidth, snapshotHeight);
            !captured) {
            Log::Error(LogUiDemo, "The Project Settings snapshot failed: {Error}",
                       ErrorCodeName(captured.Error()));
            return 7;
        }

        return 0;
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
    desc.title = GalleryTitle.Source();
    desc.icons = windowIcons.Images();
    desc.width = GalleryWidth;
    desc.height = GalleryHeight;
    desc.centerInWorkArea = true;
    desc.visible = !accessibilityCheck;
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

    // 접근성 확인은 사용자 파일을 읽지도 쓰지도 않는다.
    if (!accessibilityCheck) {
        if (auto saving = colorThemes.EnableSaving(); !saving) {
            Log::Warning(LogUiDemo, "Color theme changes will not be saved ({Error})",
                         ErrorCodeName(saving.Error()));
        }

        if (auto saving = editorSettings.EnableSaving(); !saving) {
            Log::Warning(LogUiDemo, "Editor setting changes will not be saved ({Error})",
                         ErrorCodeName(saving.Error()));
        }
    }

    // 갤러리 탭 배치다. 판이 다르거나 손상이면 기본 배치로 시작하고(26.13 D2 — 하위 호환 없음)
    // 손상 원본은 첫 저장 전에 남긴다.
    DemoSettingsFile layoutFile(allocator, LayoutFile, CorruptLayoutFile);
    bool exists = false;
    if (!accessibilityCheck && layoutFile.Read(exists) && exists) {
        if (auto restored = area.Value()->RestoreLayout(LayoutVersion, layoutFile.Bytes());
            !restored) {
            Log::Warning(LogUiDemo,
                         "The saved tab layout was not restored ({Error}); using the default "
                         "layout",
                         ErrorCodeName(restored.Error()));
            layoutFile.MarkCorrupt();
        }
    }

    if (!startTab.IsEmpty()) {
        if (auto activated = area.Value()->OpenTab(startTab); !activated) {
            Log::Warning(LogUiDemo,
                         "Unknown gallery tab '{Tab}' ({Error}); opening the default tab", startTab,
                         ErrorCodeName(activated.Error()));
        }
    }

    {
        // 창 제목·창 단추 툴팁은 묶인 레이블이다(언어 전환을 따른다 — Docs/Design/Localization
        // 9.2b절 LZ2b5).
        auto titleShaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, font);
        if (!titleShaper) {
            Log::Error(LogUiDemo, "The window title shaper could not be made: {Error}",
                       ErrorCodeName(titleShaper.Error()));
            return 1;
        }

        const SharedPtr<TextShaper> shaper = titleShaper.Value();
        UiWindowSet windows(
            allocator, renderer, gallery.Commands(), icons,
            UiWindowSet::TitleFactory::CreateLambda(
                [&allocator, shaper](const Text& title, const FontStyle& style) noexcept {
                    return MakeStyledLabel(allocator, shaper, title, style);
                }));
        windows.SetFrameStats(frameStats);
        windows.SetWindowsHidden(accessibilityCheck);
        windows.SetFontText(&font);
        // 글꼴 래스터 정책(ui.font.distance_field_*)을 창마다 그리기 앞에서 읽는다(49.2절 UO1b1).
        // 콘솔 변수는 갤러리 엔진이 띄운 설정 문맥에서만 읽는다. 쿠킹한 갤러리 콘텐츠가 없으면 그
        // 문맥이 없어 FontText의 기본 정책을 쓴다.
        if (galleryMaterials.IsLoaded()) {
            windows.SetFontRasterPolicySource(
                Delegate<text::FontRasterPolicy()>::CreateStatic(&ReadUiFontRasterPolicy));
            windows.SetFontUnloadFacesSource(
                Delegate<bool()>::CreateStatic(&ReadUiFontUnloadFacesOnFlush));
            windows.SetHangulWrappingSource(
                Delegate<text::HangulWrapping()>::CreateStatic(&ReadUiHangulWrapping));
        }

        // 개발 빌드는 모든 창에 키 보기(Ctrl+Alt+K — Docs/Design/Localization 7.8절)를 건다.
        if constexpr (!IsReleaseBuild) {
            if (auto attached = windows.SetTextKeyViewer(shaper); !attached) {
                Log::Error(LogUiDemo, "The text key viewer could not be attached: {Error}",
                           ErrorCodeName(attached.Error()));
                return 1;
            }
        }

        windows.SetWindowImages(windowIcons.Images(), eyeDropperCursor.Images(),
                                EyeDropperCursorHotspot);
        // 에셋 brush 해석기를 모든 창에 단다(Docs/Design/UiToolkit 41.16절 10항 — 쿠킹이 없으면
        // null). 해석기는 이 블록 밖에서 살지만 계약대로 블록을 나갈 때 뗀다.
        if (auto attached = windows.SetAssetResolver(galleryMaterials.AssetResolver()); !attached) {
            Log::Error(LogUiDemo, "The gallery asset resolver could not be attached: {Error}",
                       ErrorCodeName(attached.Error()));
            return 9;
        }

        ROCKS_ON_SCOPE_EXIT {
            (void)windows.SetAssetResolver(nullptr);
        };
        // 모든 창의 웹 화면에 웹 페이지 엔진을 잇는다.
        Optional<DemoWebBrowsers> webBrowsers;
        if (web::BrowserEngine* const engine = browserEngines.Engine()) {
            webBrowsers.Emplace(allocator, *engine, renderer);
            if (auto added = windows.AddListener(*webBrowsers); !added) {
                Log::Error(LogUiDemo, "Web pages could not be connected: {Error}",
                           ErrorCodeName(added.Error()));
                return 9;
            }
        }

        ROCKS_ON_SCOPE_EXIT {
            if (webBrowsers) {
                windows.RemoveListener(*webBrowsers);
            }
        };
        // 원격 이미지 완료와 에셋 brush 읽기를 유휴 중에도 반영한다(33.13절·41.16절 10항 — 읽는
        // 것이 남았으면 대기를 줄인다).
        windows.SetBackgroundUpdate(
            Delegate<bool()>::CreateLambda([&gallery, &galleryMaterials]() noexcept {
                const bool images = gallery.PumpRemoteImages();
                const bool assets = galleryMaterials.Tick(gallery::GalleryAssetWait::None);
                return images || assets;
            }));
        // 프로젝트 설정은 독 연결 없는 독립 창이다(33.13절).
        DemoProjectSettingsWindow projectSettings(allocator, windows, gallery);
        // 아래 처리기는 projectSettings를 잡는다 — projectSettings보다 먼저 뗀다(gallery는 이 블록
        // 밖에서도 산다).
        ROCKS_ON_SCOPE_EXIT {
            gallery.SetProjectSettingsOpen({});
        };
        gallery.SetProjectSettingsOpen(
            Delegate<void()>::CreateLambda([&projectSettings]() noexcept {
                if (auto opened = projectSettings.Open(); !opened) {
                    Log::Warning(LogUiDemo, "The Project Settings window could not open: {Error}",
                                 ErrorCodeName(opened.Error()));
                }
            }));
        // OS 파일 끌기는 창 Application의 외부 끌기로 가고 받는 요소(끌기 견본 파일 칸)가
        // 판정한다(36.10절 DT3 — 프로젝트 설정 창에는 받는 요소가 없어 거부다).
        windows.SetOsFileDragEnabled(true);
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
        // 창 내용은 독 영역 위에 알림 목록을 겹친다(Docs/Design/UiToolkit 41.2절 — 창 Application에
        // 단다).
        auto notifications = gallery.MakeNotificationList();
        auto windowContent = SharedPtr<Overlay>::TryMake(allocator, allocator);
        Result<void> stacked = !notifications   ? Result<void>::Failure(notifications.Error())
                               : !windowContent ? Result<void>::Failure(windowContent.Error())
                                                : windowContent.Value()->TryAddSlot(mainArea, 0);
        if (stacked) {
            stacked = windowContent.Value()->TryAddSlot(notifications.Value(), 1);
        }

        if (!stacked) {
            Log::Error(LogUiDemo, "The gallery notification layer could not be made: {Error}",
                       ErrorCodeName(stacked.Error()));
            return 9;
        }

        auto primary = windows.Add(Move(window.Value()), windowContent.Value(), GalleryTitle);
        if (!primary) {
            Log::Error(LogUiDemo, "The gallery window could not be created: {Error}",
                       ErrorCodeName(primary.Error()));
            return 9;
        }

        primary.Value()->App().SetNotificationList(notifications.Value());
        if (density) {
            if (auto applied = gallery::ApplyGalleryDensity(gallery.Context(),
                                                            primary.Value()->App(), *density);
                !applied) {
                Log::Error(LogUiDemo, "The gallery density could not be applied: {Error}",
                           ErrorCodeName(applied.Error()));
                return 9;
            }
        }

        // 독 탭을 창 밖으로 띄우고 창 사이로 옮긴다(Docs/Design/UiToolkit 33.6절). 집합보다 먼저
        // 부서진다(선언 순서).
        DockWindowController docks(allocator, windows);
        if (auto attached = docks.Attach(*primary.Value(), mainArea); !attached) {
            Log::Error(LogUiDemo, "The dock window controller could not attach: {Error}",
                       ErrorCodeName(attached.Error()));
            return 9;
        }

        if (accessibilityCheck) {
            return VerifyAccessibility(allocator, windows, *primary.Value(), gallery);
        }

        if (auto ran = windows.Run(); !ran) {
            Log::Error(LogUiDemo, "The gallery window loop stopped: {Error}",
                       ErrorCodeName(ran.Error()));
            return 9;
        }
    }

    // 탭 배치를 저장한다. 쓰기 실패 원인은 DemoSettingsFile이 남긴다.
    bool saved = true;
    Array<uint8> layoutBytes(allocator);
    if (auto serialized = area.Value()->SaveLayout(LayoutVersion, layoutBytes); !serialized) {
        Log::Error(LogUiDemo, "The tab layout could not be serialized: {Error}",
                   ErrorCodeName(serialized.Error()));
        saved = false;
    } else if (!layoutFile.Write(layoutBytes.View())) {
        saved = false;
    }

    return saved ? 0 : LayoutSaveExitCode;
}

const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription description{
        .name = "UiDemo",
        .kind = launch::ApplicationKind::EngineHost,
        // UiDemo는 자체 검사까지 늘 창을 띄우므로 창 시스템 메인 스레드 호스트를 늘 건다(macOS는
        // Cocoa run loop가 메인 스레드를 쓰고 본문은 게임 스레드에서 돈다 — Docs/Design/
        // MacPlatform.ko.md 3절. 다른 플랫폼은 본문을 바로 부른다).
        .settings = {.toolLogging = launch::ToolLogging::Stderr,
                     .mainThreadHost = &platform::RunMainThreadHost},
        .run = &Run};
    return description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
