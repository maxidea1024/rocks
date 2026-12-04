#include "EditorFrameworkModule.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/ScopeExit.h>
#include <D3D11Graphics/D3D11Device.h>
#include <PlatformWindow/Window.h>
#include <RenderBase/RenderLane.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockWindowController.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Rendering/EngineUiImages.h>
#include <UiWindowHost/Rendering/StandaloneUiLaneProcessor.h>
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
    Unsupported = 7
};

int32 ExitCode(ShellExit exit) noexcept {
    return static_cast<int32>(exit);
}

// 주 창을 만들고 셸 루프를 돈다(렌더러가 살아 있는 범위 — 16.3절).
int32 RunWindows(const EditorShellArgs& args, ui::UiRenderer& renderer) noexcept {
    Allocator& allocator = *args.allocator;
    ui::VectorImageAtlas icons(allocator, renderer);
    // 창 테두리·독·도구 부품이 엔진 공용 그림을 쓴다.
    if (auto registered = ui::RegisterEngineUiImages(icons); !registered) {
        Log::Error(LogEditorFramework, "Engine UI images could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    ui::UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetFrameStats(args.frameStats);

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

    auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
    if (!area) {
        Log::Error(LogEditorFramework, "The main dock area could not be created ({Error})",
                   ErrorCodeName(area.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    auto primary = windows.Add(Move(window.Value()), area.Value(), ShellTitle);
    if (!primary) {
        Log::Error(LogEditorFramework, "The main window could not be assembled ({Error})",
                   ErrorCodeName(primary.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    // 독 탭을 창 밖으로 띄우고 창 사이로 옮긴다(UI 툴킷 33.6절). 집합보다 먼저 부서진다.
    ui::DockWindowController docks(allocator, windows);
    if (auto attached = docks.Attach(*primary.Value(), area.Value()); !attached) {
        Log::Error(LogEditorFramework, "The dock window controller could not attach ({Error})",
                   ErrorCodeName(attached.Error()));
        return ExitCode(ShellExit::WindowFailed);
    }

    if (args.selfTest) {
        // 구조·픽셀 검사(16.6절)는 ST3d다. 지금은 프레임이 오류 없이 돌고 한 번은 그렸는지 본다.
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
    // 소프트웨어(WARP) 장치다. Direct3D 11이 없는 플랫폼은 Unsupported다(16.2절 — ST3은 Windows).
    auto created = graphics::CreateD3D11Device(allocator, {.preferSoftware = args.selfTest});
    if (!created) {
        Log::Error(LogEditorFramework,
                   "The graphics device could not be created ({Error}); Rocks Strata needs "
                   "Direct3D 11",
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
    return RunWindows(args, renderer);
}

} // namespace rocks::editor

// EditorFramework 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorFrameworkModule, EditorFramework)
