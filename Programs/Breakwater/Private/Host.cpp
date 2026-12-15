#include "Host.h"

#include <cmath>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Launch/Application.h>
#include <Platform/Thread.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace breakwater {

using namespace rocks;

namespace {

constexpr LogCategory LogHostLoop{"Breakwater.Host"};

template <class T, class... Args>
bool Make(Allocator& allocator, UniquePtr<T>& out, Args&&... args) noexcept {
    auto made = UniquePtr<T>::TryMake(allocator, Forward<Args>(args)...);
    if (!made) {
        return false;
    }

    out = Move(made.Value());
    return true;
}

} // namespace

Host::Host(Allocator& allocator, bool capture, bool gi, bool benchmark, Scene scene) noexcept
    : allocator_(allocator), queue_(allocator), notices_(allocator), capture_(capture), gi_(gi),
      benchmark_(benchmark), fixedExposure_(scene != Scene::Station), scene_(scene) {
    if (scene == Scene::Citadel) {
        camera_.Citadel(0, true);
    } else if (scene == Scene::Showroom) {
        camera_.ResetRoom();
    }
}

bool Host::Start(Engine& engine, platform::Window& window, graphics::Device& device,
                 render::EngineShaderHost& shaders) noexcept {
    constexpr uint32 InputCapacity = 512;
    window_ = &window;
    if (!queue_.TryInitialize(InputCapacity) ||
        !Make(allocator_, display_, allocator_, shaders, scene_) ||
        !Make(allocator_, lane_, allocator_, device)) {
        return false;
    }

    render::RenderLaneConfig config;
    config.mode = render::RenderLaneMode::Thread;
    config.processor = display_.Get();
    config.pump = {&PumpWindow, this};
    if (!lane_->Start(config)) {
        return false;
    }

    live_ = true;
    if (!Make(allocator_, surfaces_, allocator_, *lane_, display_->SurfaceOwner())) {
        return false;
    }

    const auto native = window.NativeHandle();
    ui::UiWindowSurfaceDesc desc;
    desc.nativeWindow = native.window;
    desc.nativeInstance = native.instance;
    desc.width = window.Width();
    desc.height = window.Height();
    desc.vsync = false;
    auto surface = surfaces_->CreateWindowSurface(desc);
    if (!surface) {
        return false;
    }

    surface_ = surface.Value();
    return OpenWorld(engine, device);
}

bool Host::OpenWorld(Engine& engine, graphics::Device& device) noexcept {
    auto* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
    auto* scenes = engine.GetSubsystem<RenderSceneEngineSubsystem>();
    if (!assets || !scenes ||
        !Make(allocator_, textures_, allocator_, assets->Manager(), *lane_, device) ||
        !Make(allocator_, caches_, allocator_, assets->Manager(), *lane_, *textures_) ||
        !Make(allocator_, connection_, allocator_, *caches_, *lane_) || !connection_->Start()) {
        return false;
    }

    // 월드를 만들기 전에 연결을 붙여 첫 스폰부터 메시와 광원 등록을 받는다.
    scenes->Attach(connection_.Get());
    const WorldSubsystemType systems[] = {ComponentAssetLoader::Type(),
                                          RenderSceneSubsystem::Type()};
    WorldCreateDesc desc;
    desc.name = "Station07";
    desc.subsystems = Span<const WorldSubsystemType>(systems);
    desc.beginPlay = false;
    auto created = engine.CreateWorld(desc);
    if (!created) {
        return false;
    }

    world_ = created.Value();
    if (auto result = station_.Populate(*world_, assets->Manager().Loader(), scene_); !result) {
        Log::Error(LogHostLoop, "Station load failed: {Error}", ErrorCodeName(result.Error()));
        return false;
    }

    return world_->BeginPlay().IsOk();
}

void Host::PumpWindow(void* user) noexcept {
    auto& host = *static_cast<Host*>(user);
    host.window_->PumpEvents(host.queue_);
}

void Host::PumpEvents(Engine& engine) noexcept {
    PumpWindow(this);
    // 한 프레임 안에서 시작하고 끝나는 드래그도 이동 순서대로 처리한다.
    using input::InputEventType;
    using input::MouseButton;
    bool left = input_.IsDown(MouseButton::Left);
    bool right = input_.IsDown(MouseButton::Right);
    float x = input_.MouseX();
    float y = input_.MouseY();
    dragX_ = 0;
    dragY_ = 0;
    for (const auto& event : queue_.Events()) {
        if (event.type == InputEventType::FocusLost) {
            left = right = false;
            dragX_ = dragY_ = 0;
        } else if (event.type == InputEventType::MouseDown ||
                   event.type == InputEventType::MouseUp) {
            const bool pressed = event.type == InputEventType::MouseDown;
            if (event.mouseButton == MouseButton::Left) {
                left = pressed;
            } else if (event.mouseButton == MouseButton::Right) {
                right = pressed;
            }

            x = event.x;
            y = event.y;
        } else if (event.type == InputEventType::MouseMove) {
            if (left || right) {
                dragX_ += event.relative ? event.deltaX : event.x - x;
                dragY_ += event.relative ? event.deltaY : event.y - y;
            }

            x = event.x;
            y = event.y;
        }
    }

    input_.BeginFrame(queue_.Events(), dropped_ != queue_.DroppedCount());
    dropped_ = queue_.DroppedCount();
    queue_.Clear();
    if (launch::IsTerminationRequested() || window_->IsCloseRequested() ||
        input_.WasPressed(input::Key::Escape)) {
        engine.RequestExit();
    }
}

void Host::Control(double seconds) noexcept {
    using input::Key;
    if (scene_ == Scene::Citadel) {
        if (input_.WasPressed(Key::R)) {
            camera_.Citadel(0, true);
        } else if (input_.WasPressed(Key::Space)) {
            camera_.ToggleFlight();
        } else if (input_.WasPressed(Key::Digit1)) {
            camera_.Citadel(0, false);
        } else if (input_.WasPressed(Key::Digit2)) {
            camera_.Citadel(18, false);
        } else if (input_.WasPressed(Key::Digit3)) {
            camera_.Citadel(36, false);
        } else if (input_.WasPressed(Key::Digit4)) {
            camera_.Citadel(60, false);
        } else if (input_.WasPressed(Key::Digit5)) {
            camera_.Citadel(90, false);
        } else if (input_.WasPressed(Key::Digit6)) {
            camera_.Riverbank();
        } else if (input_.WasPressed(Key::Digit7)) {
            camera_.Market(false);
        } else if (input_.WasPressed(Key::Digit8)) {
            camera_.Market(true);
        } else if (input_.WasPressed(Key::Digit9)) {
            camera_.Pennant();
        } else if (input_.WasPressed(Key::Digit0)) {
            camera_.Overlook();
        } else if (input_.WasPressed(Key::B)) {
            camera_.Bridge();
        } else if (input_.WasPressed(Key::M)) {
            camera_.Square();
        } else if (input_.WasPressed(Key::K)) {
            camera_.Paving();
        } else if (input_.WasPressed(Key::C)) {
            camera_.Clouds();
        } else if (input_.WasPressed(Key::Y)) {
            camera_.CloudFlyby();
        } else if (input_.WasPressed(Key::H)) {
            cloudShadows_ = !cloudShadows_;
            Log::Info(LogHostLoop, "Cloud shadows {State}", cloudShadows_ ? "on" : "off");
        } else if (input_.WasPressed(Key::J)) {
            camera_.TrackDragon();
        }
    } else if (scene_ == Scene::Showroom) {
        if (input_.WasPressed(Key::R)) {
            camera_.ResetRoom();
        } else if (input_.WasPressed(Key::Digit1)) {
            camera_.InspectDesk();
        } else if (input_.WasPressed(Key::Digit2)) {
            camera_.InspectStairs();
        } else if (input_.WasPressed(Key::Digit3)) {
            camera_.InspectWindow();
        } else if (input_.WasPressed(Key::Digit4)) {
            camera_.InspectCeramics();
        } else if (input_.WasPressed(Key::Digit5)) {
            camera_.InspectLounge();
        } else if (input_.WasPressed(Key::Digit6)) {
            camera_.InspectFinishes();
        } else if (input_.WasPressed(Key::Digit7)) {
            camera_.InspectChair();
        } else if (input_.WasPressed(Key::Digit8)) {
            camera_.InspectPlant();
        } else if (input_.WasPressed(Key::Digit9)) {
            camera_.InspectChrome();
        }
    } else if (input_.WasPressed(Key::R)) {
        camera_.Seek(0, true);
    } else if (input_.WasPressed(Key::Digit1)) {
        camera_.Seek(Coast);
    } else if (input_.WasPressed(Key::Digit2)) {
        camera_.Seek(Threshold);
    } else if (input_.WasPressed(Key::Digit3)) {
        camera_.Seek(Hall);
    } else if (input_.WasPressed(Key::Digit4)) {
        camera_.Seek(OpenHall);
    } else if (input_.WasPressed(Key::Digit5)) {
        camera_.Seek(Duration);
    }

    if (input_.WasPressed(Key::G)) {
        gi_ = !gi_;
    }

    if (input_.WasPressed(Key::F)) {
        fixedExposure_ = !fixedExposure_;
    }

    // 왼쪽은 창이 캡처한 일반 커서 좌표로, 오른쪽은 잠금 상태의 원시 이동량으로 회전한다.
    const bool looking = !camera_.Playing() && input_.IsDown(input::MouseButton::Right);
    if (looking && !pointerLocked_) {
        pointerLocked_ = window_->LockPointer(input_.MouseX(), input_.MouseY()).IsOk();
    } else if (!looking && pointerLocked_) {
        window_->UnlockPointer();
        pointerLocked_ = false;
    }

    if (camera_.Playing()) {
        camera_.Advance(seconds);
        return;
    }

    constexpr double WalkCmPerSecond = 230;
    constexpr double FastCmPerSecond = 860;
    constexpr double DegreesPerPixel = 0.14;
    const auto axis = [&](Key positive, Key negative) noexcept {
        return (input_.IsDown(positive) ? 1.0 : 0.0) - (input_.IsDown(negative) ? 1.0 : 0.0);
    };
    const Vec3d local(axis(Key::W, Key::S), axis(Key::D, Key::A), axis(Key::E, Key::Q));
    const double speed = input_.IsDown(Key::LeftShift) ? FastCmPerSecond : WalkCmPerSecond;
    const double scale =
        seconds * (scene_ == Scene::Citadel ? 2.5 : 1.0) * speed / math::Max(1.0, local.Length());
    camera_.Fly(dragX_ * DegreesPerPixel, -dragY_ * DegreesPerPixel, local.x * scale,
                local.y * scale, local.z * scale);
}

void Host::BeginFrame(Engine& engine) noexcept {
    if (!window_->Width() || !window_->Height()) {
        return;
    }

    if (!ready_) {
        constexpr double LoadingTimeout = 120;
        loadingSeconds_ += engine.Time().deltaSeconds;
        if (loadingSeconds_ >= LoadingTimeout) {
            Log::Error(LogHostLoop, "Timed out waiting for the station meshes");
            failed_ = true;
            engine.RequestExit();
        }

        return;
    }

    if (capture_) {
        if (captureTick_ > Capture::Warmup) {
            camera_.Advance(1.0 / Capture::TickRate);
        }

        if (scene_ == Scene::Station && !station_.MoveShutters(*world_, camera_.Aperture())) {
            failed_ = true;
            engine.RequestExit();
        }

        return;
    }

    if (input_.WasPressed(input::Key::V) && !station_.ToggleVolumetricFog(*world_)) {
        Log::Error(LogHostLoop, "Failed to toggle volumetric fog");
        failed_ = true;
        engine.RequestExit();
        return;
    }

    const bool touring = camera_.Playing();
    if (benchmark_ && scene_ == Scene::Showroom) {
        // 8초 예열 뒤 12초 동안 좌우를 둘러보며 전진·후진한다. 시간 간격은 실측값이다.
        constexpr double Warmup = 8.0;
        constexpr double Duration = 12.0;
        constexpr double Rate = 6.283185307179586 / Duration;
        const double dt = engine.Time().deltaSeconds;
        const double start = roomBenchmarkSeconds_;
        roomBenchmarkSeconds_ += dt;
        if (start >= Warmup && start < Warmup + Duration) {
            const double t = (start - Warmup) * Rate;
            const double next = math::Min(roomBenchmarkSeconds_ - Warmup, Duration) * Rate;
            camera_.Fly(55 * (std::sin(next) - std::sin(t)),
                        12 * (std::sin(2 * next) - std::sin(2 * t)),
                        90 * (std::cos(t) - std::cos(next)), 0, 0);
            Log::Info(LogHostLoop,
                      "Room frame {Frame} delta_us {Delta} width {Width} height {Height}", frame_,
                      static_cast<uint64>(dt * 1000000.0 + 0.5), window_->Width(),
                      window_->Height());
            if (roomBenchmarkSeconds_ >= Warmup + Duration) {
                camera_.ResetRoom();
                Log::Info(LogHostLoop, "Room benchmark complete");
            }
        }
    }

    if (benchmark_ && (touring || camera_.Tracking())) {
        Log::Info(LogHostLoop, "Tour frame {Frame} delta_us {Delta}", frame_,
                  static_cast<uint64>(engine.Time().deltaSeconds * 1000000.0 + 0.5));
    }

    sampleSeconds_ += engine.Time().deltaSeconds;
    if (sampleSeconds_ >= 2.0) {
        const auto tenths =
            static_cast<uint32>((frame_ - sampleStartFrame_) * 10.0 / sampleSeconds_ + 0.5);
        char buffer[96];
        FixedStringBuilder title{Span<char>(buffer)};
        if (title.TryAppendFormat("Rocks | Breakwater 07 | {}.{} FPS", tenths / 10, tenths % 10)) {
            (void)window_->SetTitle(title.View());
        }

        sampleStartFrame_ = frame_;
        sampleSeconds_ = 0;
    }

    Control(engine.Time().deltaSeconds);
    if (scene_ == Scene::Citadel && !station_.FlyDragon(*world_, engine.Time().deltaSeconds)) {
        failed_ = true;
        engine.RequestExit();
        return;
    }
    if (touring && !camera_.Playing()) {
        Log::Info(LogHostLoop,
                  "Free camera: WASD move, mouse drag look, Q/E descend/ascend, Shift fast");
    }

    if (scene_ == Scene::Station && !station_.MoveShutters(*world_, camera_.Aperture())) {
        failed_ = true;
        engine.RequestExit();
    }
}

uint32 Host::View(void* user, World&, Span<render::ViewDesc> views) noexcept {
    auto& host = *static_cast<Host*>(user);
    if (views.IsEmpty()) {
        return 0;
    }

    const Shot shot = host.camera_.Tracking() ? host.station_.DragonView() : host.camera_.View();
    auto& out = views[0];
    out.id = render::ViewId{SlotHandle{0, 1}};
    out.cameraLocation = Vec3d(shot.forward, shot.right, shot.height);
    out.cameraRotation = Rotator<double>(shot.pitch, shot.yaw, 0);
    out.horizontalFov = math::DegreesToRadians(shot.fov);
    out.outputSize = IntVec2(static_cast<int32>(host.window_->Width()),
                             static_cast<int32>(host.window_->Height()));
    out.bufferSize = out.renderSize = out.outputSize;
    out.frameIndex = host.frame_;
    out.cut = host.camera_.Cut();
    out.cloudShadows = host.cloudShadows_;
    out.renderPath = render::RenderPath::Deferred;
    out.post.dynamicGlobalIlluminationMethod =
        host.gi_ ? render::DynamicGiMethod::VoxelConeTracing : render::DynamicGiMethod::None;
    constexpr float MinimumEv = -2.0f;
    out.post.exposureMinEv100 = MinimumEv;
    // 밝은 출입구도 측광에 포함해 셔터의 역광과 실내 조명의 대비를 유지한다.
    out.post.exposureBias = -1.0f;
    out.post.exposureLowPercent = 30.0f;
    out.post.exposureHighPercent = 98.0f;
    const bool room = host.scene_ == Scene::Showroom;
    out.post.bloomIntensity = room ? 0.04f : host.scene_ == Scene::Citadel ? 0.09f : 0.2f;
    out.post.fxaaAfterTemporal = room;
    if (room) {
        // 고정 노출에서 햇빛을 받는 디딤판과 그늘진 가구의 명암을 함께 보존한다.
        out.post.filmSlope = 0.60f;
        out.post.filmToe = 0.39f;
        out.post.filmWhiteClip = 0.02f;
    }

    if (host.fixedExposure_) {
        out.post.exposureMethod = render::AutoExposureMethod::Manual;
        // f/2, 1/64초, ISO 100으로 EV100 8을 고정해 문 개방 전후를 비교한다.
        out.post.applyPhysicalCameraExposure = true;
        out.post.cameraFstop = 2;
        // 쇼룸은 EV100 6으로 고정한다.
        out.post.cameraShutterSpeed = host.scene_ == Scene::Citadel ? 318 : room ? 16 : 64;
        out.post.cameraIso = 100;
        out.post.exposureBias = 0;
    }

    return 1;
}

bool Host::Submit() noexcept {
    notices_.Clear();
    if (!lane_->Notices().TakeAll(notices_)) {
        return false;
    }

    (void)textures_->HandleNotices(notices_.View());
    (void)caches_->HandleNotices(notices_.View());
    (void)textures_->Update();
    caches_->Update();
    connection_->Update();

    auto ticket = lane_->BeginFrame();
    if (!ticket) {
        Log::Error(LogHostLoop, "Render lane begin failed: {Error}", ErrorCodeName(ticket.Error()));
        return false;
    }

    // 앞 프레임을 기다리는 동안에도 PumpWindow가 최소화 메시지를 처리할 수 있다.
    // 0 크기의 view나 스왑 체인을 제출하지 않고, 복원된 뒤 장면 변경을 한 번에 보낸다.
    if (!window_->Width() || !window_->Height()) {
        lane_->AbandonFrame(Move(ticket.Value()));
        return !capture_;
    }

    RenderSceneFrame scene;
    if (!connection_->BuildFrame(lane_->Arena(ticket.Value()), &View, this, scene)) {
        connection_->Commit(false);
        lane_->AbandonFrame(Move(ticket.Value()));
        return false;
    }

    Frame packet{surface_, window_->Width(), window_->Height(), scene.packets, scene.removedScenes};
    packet.capture = capture_ && ready_ && captureTick_ >= Capture::Warmup && captureTick_ % 2 == 0;
    packet.snapshot = !capture_ && ready_ && input_.WasPressed(input::Key::P);
    const bool accepted =
        lane_->SubmitFrame(Move(ticket.Value()), Move(packet), &Display::Draw).IsOk();
    connection_->Commit(accepted);
    if (accepted && !scene.packets.IsEmpty()) {
        ++frame_;
        camera_.Submitted();
        const auto* renderScene = world_->GetSubsystem<RenderSceneSubsystem>();
        if (!ready_ && renderScene && renderScene->PendingPrimitives() == 0) {
            ready_ = true;
            sampleStartFrame_ = frame_;
            if (capture_) {
                if (scene_ == Scene::Station) {
                    camera_.Seek(Hall, true);
                }
                return true;
            }

            if (scene_ == Scene::Citadel) {
                Log::Info(LogHostLoop, "Citadel. R restart, Space flight, 0-9 views, B bridge, M "
                                       "market, K paving, C clouds, Y cloud flyby, H cloud "
                                       "shadows, J dragon, G GI, V fog");
            } else if (scene_ == Scene::Showroom) {
                Log::Info(LogHostLoop,
                          "GI room. R reset, G GI, F exposure, V volumetric fog, Esc exit");
            } else {
                Log::Info(LogHostLoop, "Tour started. 1-5 views, R replay, G GI, F exposure, V "
                                       "volumetric fog, Esc exit");
            }
        } else if (capture_ && ready_) {
            ++captureTick_;
        }
    }

    return accepted;
}

void Host::EndFrame(Engine& engine) noexcept {
    if (!window_->Width() || !window_->Height()) {
        if (capture_) {
            failed_ = true;
            engine.RequestExit();
        } else {
            // 최소화하면 Present 대기도 사라지므로 이벤트를 확인할 간격을 둔다.
            platform::SleepFor(16);
        }
        return;
    }

    if (!Submit()) {
        Log::Error(LogHostLoop, "Frame submission failed");
        failed_ = true;
        engine.RequestExit();
    } else if (capture_ && captureTick_ == Capture::End) {
        engine.RequestExit();
    }
}

void Host::BeginShutdown(Engine&) noexcept {
    if (pointerLocked_) {
        window_->UnlockPointer();
        pointerLocked_ = false;
    }

    if (caches_) {
        caches_->Shutdown();
    }
    if (textures_) {
        textures_->Shutdown();
    }
    if (live_) {
        lane_->BlockFrames();
    }
}

Result<void> Host::CompleteInFlightWork(Engine&) noexcept {
    if (!live_) {
        return Result<void>::Success();
    }

    if (auto idle = lane_->WaitFramesIdle(); !idle) {
        return idle;
    }

    if (auto posted = lane_->PostResource(CloseDisplay{}, &Display::Close); !posted) {
        return posted;
    }

    auto marker = lane_->PostMarker();
    return marker ? lane_->WaitMarker(marker.Value()) : Result<void>::Failure(marker.Error());
}

Result<uint64> Host::DrainShutdownCleanup(Engine&) noexcept {
    return live_ ? lane_->DrainRetires() : Result<uint64>::Success(0);
}

Result<void> Host::VerifyShutdownClosure(Engine&) noexcept {
    return live_ ? lane_->CloseResources() : Result<void>::Success();
}

Result<void> Host::StopExecutors(Engine&) noexcept {
    return live_ ? lane_->Stop() : Result<void>::Success();
}

} // namespace breakwater
