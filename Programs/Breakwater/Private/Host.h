#pragma once

#include "Scene.h"

#include "CameraRig.h"
#include "Display.h"
#include "Station.h"

#include <Engine/Engine.h>
#include <Input/InputEvent.h>
#include <Input/InputState.h>
#include <PlatformWindow/Window.h>
#include <UiRender/LaneUiRenderer.h>
#include <WorldIntegration/Rendering/RenderSceneCaches.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

namespace breakwater {

// 게임 스레드 전용이다. 엔진은 이 hook을 빌리므로 엔진보다 먼저 만들고 나중에 파괴한다.
// Start는 Engine 초기화 뒤 한 번만 부른다. 중간에 실패해도 Engine::Shutdown이 열린 단계만 닫는다.
class Host final : public rocks::EngineLoopHooks {
public:
    Host(rocks::Allocator& allocator, bool capture, bool gi, bool benchmark, Scene scene) noexcept;

    bool Start(rocks::Engine& engine, rocks::platform::Window& window,
               rocks::graphics::Device& device, rocks::render::EngineShaderHost& shaders) noexcept;

    void PumpEvents(rocks::Engine& engine) noexcept override;
    void BeginFrame(rocks::Engine& engine) noexcept override;
    void EndFrame(rocks::Engine& engine) noexcept override;
    void BeginShutdown(rocks::Engine& engine) noexcept override;
    rocks::Result<void> CompleteInFlightWork(rocks::Engine& engine) noexcept override;
    rocks::Result<rocks::uint64> DrainShutdownCleanup(rocks::Engine& engine) noexcept override;
    rocks::Result<void> VerifyShutdownClosure(rocks::Engine& engine) noexcept override;
    rocks::Result<void> StopExecutors(rocks::Engine& engine) noexcept override;

    bool Failed() const noexcept {
        return failed_;
    }

private:
    static void PumpWindow(void* user) noexcept;
    static rocks::uint32 View(void* user, rocks::World& world,
                              rocks::Span<rocks::render::ViewDesc> views) noexcept;
    bool Submit() noexcept;
    void Control(double seconds) noexcept;
    bool OpenWorld(rocks::Engine& engine, rocks::graphics::Device& device) noexcept;

    rocks::Allocator& allocator_;
    rocks::input::InputQueue queue_;
    rocks::input::InputState input_;
    rocks::uint64 dropped_ = 0;
    float dragX_ = 0;
    float dragY_ = 0;
    rocks::platform::Window* window_ = nullptr;
    rocks::World* world_ = nullptr;
    rocks::UniquePtr<Display> display_;
    rocks::UniquePtr<rocks::render::RenderLane> lane_;
    rocks::UniquePtr<rocks::ui::LaneUiRenderer> surfaces_;
    rocks::ui::UiWindowSurfaceId surface_;
    rocks::UniquePtr<rocks::TextureRenderCache> textures_;
    rocks::UniquePtr<rocks::RenderSceneCaches> caches_;
    rocks::UniquePtr<rocks::RenderSceneConnection> connection_;
    rocks::Array<rocks::render::RenderNotice> notices_;
    Station station_;
    CameraRig camera_;
    rocks::uint32 frame_ = 0;
    double loadingSeconds_ = 0;
    double roomBenchmarkSeconds_ = 0;
    double sampleSeconds_ = 0;
    rocks::uint32 sampleStartFrame_ = 0;
    // 제출이 승인된 프레임만 센다. 최소화와 로딩 중에는 촬영 시계가 멈춘다.
    rocks::uint32 captureTick_ = 0;
    bool capture_ = false;
    bool live_ = false;
    bool failed_ = false;
    bool ready_ = false;
    bool pointerLocked_ = false;
    bool gi_ = true;
    bool cloudShadows_ = true;
    bool benchmark_ = false;
    bool fixedExposure_ = false;
    Scene scene_ = Scene::Station;
};

} // namespace breakwater
