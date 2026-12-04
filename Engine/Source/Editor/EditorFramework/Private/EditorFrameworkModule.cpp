#include "EditorFrameworkModule.h"

#include "Shell/ShellContent.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Style/StrataStyle.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/ScopeExit.h>
#include <Graphics/GraphicsBackendRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <PlatformWindow/Window.h>
#include <RenderBase/RenderLane.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockWindowController.h>
#include <ToolFontSet/ToolFontSet.h>
#include <UiCore/StyleRegistry.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Rendering/EngineUiImages.h>
#include <UiWindowHost/Rendering/StandaloneUiLaneProcessor.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 주 창 제목과 기본 크기(논리 픽셀)다.
constexpr StringView ShellTitle = "Rocks Strata";
constexpr uint32 ShellWidth = 1600;
constexpr uint32 ShellHeight = 900;
// self-test가 셸을 그리는 프레임 수다(배치·표면 기록이 자리 잡을 만큼).
constexpr uint32 SelfTestFrames = 3;

// 셸 종료 코드다(호스트가 그대로 돌려준다).
enum class ShellExit : int32 {
    Success = 0,
    InvalidArguments = 2,
    DeviceFailed = 3,
    LaneFailed = 4,
    WindowFailed = 5,
    LoopFailed = 6,
    Unsupported = 7,
    FontsFailed = 8,
    SelfTestFailed = 9
};

int32 ExitCode(ShellExit exit) noexcept {
    return static_cast<int32>(exit);
}

// self-test 구조 검사다(16.6절 — 픽셀 표본은 ST3d): 메뉴 수, 기본 패널 둘이 열림, 독 영역이 상태
// 표시줄 위에 있고 둘 다 크기가 있다.
bool CheckShellStructure(const ShellContent& content, const ui::MenuBar* menu) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Shell self-test check failed: {Check}", what);
            passed = false;
        }
    };
    expect(menu != nullptr && menu->MenuCount() == ShellMenuCount, "main menu has the fixed menus");
    expect(content.statusBar->GetStyleBrush().HasValue(),
           "the status bar background comes from StrataStyle");
    expect(content.area->IsOpen(LogPanelId) && content.area->IsOpen(PartsPanelId),
           "the default panels are open");
    // 배치 오차를 받아 주는 거리(창 픽셀)다.
    constexpr float LayoutTolerance = 0.5f;
    auto area = content.area->GetGeometry().WindowBounds();
    auto status = content.statusBar->GetGeometry().WindowBounds();
    expect(area && area.Value().max.x > area.Value().min.x &&
               area.Value().max.y > area.Value().min.y,
           "the dock area has a size");
    expect(status && status.Value().max.x > status.Value().min.x &&
               status.Value().max.y > status.Value().min.y,
           "the status bar has a size");
    expect(area && status && area.Value().max.y <= status.Value().min.y + LayoutTolerance,
           "the status bar is below the dock area");
    return passed;
}

// 글자 레이블을 셸 글꼴로 셰이핑해 만드는 함수다(제목·메뉴·탭·패널 — 셰이핑 실패는 원인을
// 남긴다). Delegate는 복사되지 않으므로 쓰는 곳마다 새로 만든다.
PanelLabelFactory MakeLabelFactory(Allocator& allocator, ui::FontText& font) noexcept {
    ui::FontText* shaper = &font;
    Allocator* labels = &allocator;
    return PanelLabelFactory::CreateLambda(
        [labels, shaper](StringView text,
                         const ui::FontStyle& style) noexcept -> Result<SharedPtr<ui::TextLabel>> {
            auto label = SharedPtr<ui::TextLabel>::TryMake(*labels, *labels);
            if (!label) {
                return label;
            }

            if (auto shaped = shaper->SetText(*label.Value(), text, style); !shaped) {
                Log::Error(LogEditorFramework, "Shell text could not be shaped ({Error}): {Text}",
                           ErrorCodeName(shaped.Error()), text);
                return Result<SharedPtr<ui::TextLabel>>::Failure(shaped.Error());
            }

            return label;
        });
}

// 셸 스타일 등록부와 그 안의 StrataStyle 집합이다(집합은 셸 수명 동안 SharedPtr로 쥔다 — 등록부의
// FindSetRaw 주소는 다음 등록까지만 유효하다).
struct ShellStyles {
    SharedPtr<ui::StyleRegistry> registry;
    SharedPtr<ui::StyleSet> strata;
};

// 셸 스타일 등록부를 만든다: 표준 집합 위에 StrataStyle(부모 EditorStyle)을 등록한다(16.13절).
Result<ShellStyles> MakeShellStyles(Allocator& allocator) noexcept {
    auto registry = ui::CreateStandardStyleRegistry(allocator);
    if (!registry) {
        return Result<ShellStyles>::Failure(registry.Error());
    }

    auto strata = SharedPtr<ui::StyleSet>::TryMake(allocator, allocator);
    if (!strata) {
        return Result<ShellStyles>::Failure(strata.Error());
    }

    Result<void> added = AddStrataStyles(*strata.Value());
    if (added) {
        added = registry.Value()->Register(StrataStyleName, strata.Value());
    }

    if (!added) {
        return Result<ShellStyles>::Failure(added.Error());
    }

    return Result<ShellStyles>::Success({.registry = registry.Value(), .strata = strata.Value()});
}

// 주 창을 만들고 셸 루프를 돈다(렌더러·글꼴이 살아 있는 범위 — 16.3절).
int32 RunWindows(const EditorShellArgs& args, ui::UiRenderer& renderer,
                 ui::FontText& font) noexcept {
    Allocator& allocator = *args.allocator;
    const PanelLabelFactory makeLabel = MakeLabelFactory(allocator, font);
    // 셸 문자열 catalog다. 번역 catalog 파일·culture 설정은 SO10 후속이라 지금은 비어 원문이
    // 보인다(16.13절).
    const CatalogSnapshot catalog;
    ShellTexts texts(allocator);
    if (auto resolved = texts.Resolve(catalog); !resolved) {
        Log::Error(LogEditorFramework, "The shell texts could not be resolved ({Error})",
                   ErrorCodeName(resolved.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    auto styles = MakeShellStyles(allocator);
    if (!styles) {
        Log::Error(LogEditorFramework, "The shell styles could not be registered ({Error})",
                   ErrorCodeName(styles.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    const ShellResources resources{
        .texts = texts, .styles = *styles.Value().registry, .strata = *styles.Value().strata};
    ui::VectorImageAtlas icons(allocator, renderer);
    // 창 테두리·독·도구 부품이 엔진 공용 그림을 쓴다.
    if (auto registered = ui::RegisterEngineUiImages(icons); !registered) {
        Log::Error(LogEditorFramework, "Engine UI images could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    auto content = BuildShellContent(allocator, makeLabel, resources);
    if (!content) {
        Log::Error(LogEditorFramework, "The shell content could not be built ({Error})",
                   ErrorCodeName(content.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 등록부는 창 집합보다 먼저 만들어 나중에 부순다(창 안 독 탭이 spawner로 등록 항목을 가리킨다 —
    // 창이 먼저 사라져야 한다). 독 영역(content)은 등록부보다 오래 살지만 부술 때 spawner를
    // 부르지 않는다.
    PanelRegistry panels(allocator, *content.Value().area, catalog,
                         MakeLabelFactory(allocator, font));
    ui::UiWindowSet windows(allocator, renderer, {}, icons, MakeLabelFactory(allocator, font));
    windows.SetFrameStats(args.frameStats);
    if (auto styled = windows.SetStyleRegistry(styles.Value().registry); !styled) {
        Log::Error(LogEditorFramework, "The shell styles could not be set ({Error})",
                   ErrorCodeName(styled.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    windows.SetAppStyle(StrataStyleName);
    // 주 메뉴는 창 조립 때 만들어진다(제목 막대 왼쪽). self-test가 검사하려고 붙잡는다.
    SharedPtr<ui::MenuBar> menu;
    windows.SetMainMenu(ui::UiWindowSet::MainMenuFactory::CreateLambda(
        [&allocator, &panels, &makeLabel, &texts,
         &menu](ui::Application& app,
                platform::Window& owner) noexcept -> Result<SharedPtr<ui::Element>> {
            auto built = BuildShellMenu(allocator, app, owner, panels, makeLabel, texts);
            if (!built) {
                Log::Error(LogEditorFramework, "The main menu could not be built ({Error})",
                           ErrorCodeName(built.Error()));
                return Result<SharedPtr<ui::Element>>::Failure(built.Error());
            }

            menu = built.Value();
            return Result<SharedPtr<ui::Element>>::Success(built.Value());
        }));

    platform::WindowDesc desc;
    desc.title = ShellTitle;
    desc.width = ShellWidth;
    desc.height = ShellHeight;
    desc.centerInWorkArea = true;
    desc.visible = !args.selfTest;
    // 에디터처럼 OS 테두리 없이 제목 막대·창 버튼을 직접 그린다(UI 툴킷 9.1절 UW7b). 못 쓰는
    // 플랫폼은 OS 테두리로 연다.
    desc.frame = platform::WindowFrame::Custom;
    auto window = platform::Window::Create(allocator, desc);
    if (!window && window.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        window = platform::Window::Create(allocator, desc);
    }

    if (!window) {
        Log::Error(LogEditorFramework, "The main window could not be created ({Error})",
                   ErrorCodeName(window.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    auto primary = windows.Add(Move(window.Value()), content.Value().root, ShellTitle);
    if (!primary) {
        Log::Error(LogEditorFramework, "The main window could not be assembled ({Error})",
                   ErrorCodeName(primary.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 독 탭을 창 밖으로 띄우고 창 사이로 옮긴다(UI 툴킷 33.6절). 집합보다 먼저 부서진다.
    ui::DockWindowController docks(allocator, windows);
    if (auto attached = docks.Attach(*primary.Value(), content.Value().area); !attached) {
        Log::Error(LogEditorFramework, "The dock window controller could not attach ({Error})",
                   ErrorCodeName(attached.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    if (auto registered = RegisterShellPanels(panels, makeLabel, resources); !registered) {
        return ExitCode(ShellExit::WindowFailed);
    }

    if (args.selfTest) {
        // 프레임이 오류 없이 돌고 한 번은 그렸는지, 셸 구조가 맞는지 본다(픽셀 표본은 ST3d).
        bool painted = false;
        for (uint32 frame = 0; frame < SelfTestFrames; ++frame) {
            auto stepped = windows.Step();
            if (!stepped) {
                Log::Error(LogEditorFramework, "The shell frame failed ({Error})",
                           ErrorCodeName(stepped.Error()));
                return ExitCode(ShellExit::LoopFailed);
            }

            painted = painted || stepped.Value();
        }

        if (!painted) {
            Log::Error(LogEditorFramework, "The shell self-test drew no frame");
            return ExitCode(ShellExit::LoopFailed);
        }

        if (!CheckShellStructure(content.Value(), menu.Get())) {
            return ExitCode(ShellExit::SelfTestFailed);
        }

        Log::Info(LogEditorFramework, "Shell self-test passed");
        return ExitCode(ShellExit::Success);
    }

    if (auto ran = windows.Run(); !ran) {
        Log::Error(LogEditorFramework, "The shell loop stopped ({Error})",
                   ErrorCodeName(ran.Error()));
        return ExitCode(ShellExit::LoopFailed);
    }

    return ExitCode(ShellExit::Success);
}

} // namespace

int32 EditorFrameworkModule::RunShell(const EditorShellArgs& args) noexcept {
    if (args.allocator == nullptr || args.modules == nullptr) {
        Log::Error(LogEditorFramework,
                   "The shell was started without an allocator or module loader");
        return ExitCode(ShellExit::InvalidArguments);
    }

    // 오프스크린 캡처(16.6절)는 ST3d다. 그 전에는 받지 않는다(창을 띄우고 멈춰 있지 않게).
    if (args.snapshot) {
        Log::Error(LogEditorFramework, "Shell snapshots are not supported yet");
        return ExitCode(ShellExit::Unsupported);
    }

    // 창을 띄우는 실행은 모니터별 DPI를 인식한다(UI 툴킷 19.2절). self-test는 배율 1이다.
    if (!args.selfTest) {
        (void)platform::EnableHighDpiAwareness();
    }

    Allocator& allocator = *args.allocator;
    // 장치는 렌더 lane이 소유하고 UI는 LaneUiRenderer로만 그린다(UI 툴킷 18.5절). self-test는
    // 소프트웨어 장치다.
    // backend는 호스트가 고르고 그 모듈이 등록부에 장치 생성 함수를 넣었다(16.12절).
    auto* backends = args.modules->Services().Find<graphics::GraphicsBackendRegistry>();
    const graphics::GraphicsDeviceFactory create =
        backends != nullptr ? backends->Factory(args.graphicsBackend) : nullptr;
    if (create == nullptr) {
        Log::Error(LogEditorFramework, "No device factory is registered for the {Backend} backend",
                   StringView(graphics::BackendName(args.graphicsBackend)));
        return ExitCode(ShellExit::DeviceFailed);
    }

    auto created = create(allocator, {.preferSoftware = args.selfTest}, nullptr);
    if (!created) {
        Log::Error(LogEditorFramework,
                   "The {Backend} graphics device could not be created ({Error})",
                   StringView(graphics::BackendName(args.graphicsBackend)),
                   ErrorCodeName(created.Error()));
        return ExitCode(ShellExit::DeviceFailed);
    }

    ui::StandaloneUiLaneProcessor processor(allocator);
    render::RenderLane lane(allocator, *created.Value());
    render::RenderLaneConfig config;
    config.mode = render::RenderLaneMode::Thread;
    config.processor = &processor;
    config.pump = ui::StandaloneUiLaneProcessor::Pump();
    if (auto started = lane.Start(config); !started) {
        Log::Error(LogEditorFramework, "The render lane could not start ({Error})",
                   ErrorCodeName(started.Error()));
        return ExitCode(ShellExit::LaneFailed);
    }

    // 렌더러 자원을 쓰는 객체(RunWindows 안)가 모두 부서진 뒤, 장치보다 먼저 lane을 닫는다.
    ROCKS_ON_SCOPE_EXIT {
        if (auto shut = lane.Shutdown(); !shut) {
            Log::Error(LogEditorFramework, "The render lane did not shut down cleanly ({Error})",
                       ErrorCodeName(shut.Error()));
        }
    };
    ui::LaneUiRenderer renderer(allocator, lane, processor.Ui());
    // ICU 데이터(fonts)는 글꼴 backend(font 안)보다 오래 살아야 하므로 먼저 만든다. 구성은 도구
    // 글꼴 묶음, backend 생성(ClientOnly)은 여기다(16.4절).
    if (!fonts_) {
        auto made = UniquePtr<ui::ToolFontSet>::TryMake(allocator, allocator);
        if (!made) {
            Log::Error(LogEditorFramework, "The shell font set could not be allocated ({Error})",
                       ErrorCodeName(made.Error()));
            return ExitCode(ShellExit::FontsFailed);
        }

        fonts_ = Move(made.Value());
        // 실패 원인은 ToolFontSet이 Error로 남긴다.
        if (!fonts_->Load()) {
            return ExitCode(ShellExit::FontsFailed);
        }

        if (auto ready = text::InitializeTextLibraries(fonts_->IcuData()); !ready) {
            Log::Error(LogEditorFramework, "The text libraries could not be initialized ({Error})",
                       ErrorCodeName(ready.Error()));
            return ExitCode(ShellExit::FontsFailed);
        }
    }

    ui::FontText font(allocator, renderer);
    auto backend = text::CreateTextBackend({.allocator = &allocator});
    if (!backend) {
        Log::Error(LogEditorFramework, "The text backend could not be created ({Error})",
                   ErrorCodeName(backend.Error()));
        return ExitCode(ShellExit::FontsFailed);
    }

    if (auto initialized = font.Initialize(Move(backend.Value()), fonts_->Spec()); !initialized) {
        Log::Error(LogEditorFramework, "The shell font could not be initialized ({Error})",
                   ErrorCodeName(initialized.Error()));
        return ExitCode(ShellExit::FontsFailed);
    }

    return RunWindows(args, renderer, font);
}

} // namespace rocks::editor

// EditorFramework 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorFrameworkModule, EditorFramework)
