#include "TryoutGameScreen.h"

#include "TryoutPlayerView.h"
#include "TryoutWorldSource.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/EditorViewSettings.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/TryoutViewports.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <UiFramework/Layout/Overlay.h>
#include <World/Camera/NearClipPlane.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>

// Tryout 세션 하나의 게임 화면이다(Docs/Design/RocksStrata 53.3·53.4절).
namespace rocks::editor {

TryoutGameScreen::TryoutGameScreen(Allocator& allocator, const TryoutGameScreenArgs& args) noexcept
    : allocator_(allocator), args_(args),
      views_(args.views != nullptr ? args.views
                                   : (args.scenes != nullptr ? &args.scenes->Views() : nullptr)),
      input_(allocator, args.input), ui_(args.ui),
      streamingView_(args.viewports, args.startsEjected), postLayers_(allocator) {
}

TryoutGameScreen::~TryoutGameScreen() noexcept {
    Close();
}

Result<void> TryoutGameScreen::OnSubsystemsReady(Engine& engine) noexcept {
    auto* rendering = engine.GetSubsystem<RenderSceneEngineSubsystem>();
    if (rendering != nullptr && args_.scenes != nullptr) {
        rendering->Attach(args_.scenes->SceneConnection());
    }

    if (auto attached = input_.Attach(engine); !attached) {
        Log::Error(LogEditorFramework,
                   "The Tryout game UI could not be attached ({Error}); the game runs without it",
                   ErrorCodeName(attached.Error()));
    }

    // 게임이 BeginPlay에서 화면을 만들기 전에 셰이퍼와 렌더러가 있어야 한다.
    if (GameViewportUi* viewport = input_.Viewport(); viewport != nullptr) {
        if (auto attached = ui_.Attach(engine, *viewport); !attached) {
            Log::Error(LogEditorFramework,
                       "The Tryout game UI has no renderer ({Error}); it takes input but is not "
                       "drawn",
                       ErrorCodeName(attached.Error()));
        }
    }

    return Result<void>::Success();
}

void TryoutGameScreen::PumpEvents(Engine&) noexcept {
    input_.Pump();
}

void TryoutGameScreen::BeginShutdown(Engine&) noexcept {
    if (view_) {
        view_->SetGameUi({});
    }

    ui_.Detach();
    input_.Detach();
}

void TryoutGameScreen::OnWorldCreated(Engine&, World& world) noexcept {
    // 등록은 World와 함께 없어진다.
    if (auto added = world.AddStreamingSourceProvider(streamingView_); !added) {
        Log::Warning(LogEditorFramework,
                     "The Tryout World '{World}' cannot stream around the ejected view ({Error})",
                     world.Name(), ErrorCodeName(added.Error()));
    }
}

void TryoutGameScreen::OnWorldEnding(Engine&, World& world) noexcept {
    ui_.ReleaseWorld(world);
    if (args_.worlds != nullptr) {
        args_.worlds->Release(world);
    }
}

Result<void> TryoutGameScreen::Open(GameInstanceClient& client) noexcept {
    if (view_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto view = SharedPtr<TryoutGameView>::TryMake(allocator_, allocator_, args_.scenes);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    view_ = Move(view.Value());
    auto content = MakeContent();
    if (!content) {
        Log::Warning(LogEditorFramework,
                     "The Tryout mouse hint could not be made ({Error}); the game view runs "
                     "without it",
                     ErrorCodeName(content.Error()));
        hint_.Reset();
    }

    if (args_.viewports != nullptr) {
        MakeToolBarHint();
        args_.viewports->Show(content ? Move(content.Value()) : SharedPtr<ui::Element>(view_),
                              toolBarHint_);
    }

    input_.Open(client, view_);
    if (hint_) {
        hint_->Start();
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> TryoutGameScreen::MakeContent() noexcept {
    using Out = Result<SharedPtr<ui::Element>>;
    if (!args_.mouseHint.shaper) {
        return Out::Success(view_);
    }

    auto stack = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto hint = SharedPtr<TryoutMouseHint>::TryMake(allocator_, allocator_);
    if (!stack || !hint) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> built = hint.Value()->Initialize(args_.mouseHint);
    if (built) {
        built = stack.Value()->TryAddChild(view_);
    }

    if (built) {
        built = stack.Value()->TryAddChild(hint.Value());
    }

    if (!built) {
        (void)stack.Value()->RemoveChild(*view_);
        return Out::Failure(built.Error());
    }

    hint_ = Move(hint.Value());
    return Out::Success(Move(stack.Value()));
}

void TryoutGameScreen::MakeToolBarHint() noexcept {
    if (!args_.mouseHint.shaper) {
        return;
    }

    auto label = SharedPtr<TryoutMouseLabel>::TryMake(allocator_, allocator_);
    Result<void> built =
        label
            ? label.Value()->Initialize({.shaper = args_.mouseHint.shaper,
                                         .commands = args_.mouseHint.commands,
                                         .text = ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground),
                                         .icon = ui::ThemeSlot::Foreground})
            : Result<void>::Failure(label.Error());
    if (!built) {
        Log::Warning(LogEditorFramework,
                     "The Tryout tool bar mouse hint could not be made ({Error})",
                     ErrorCodeName(built.Error()));
        return;
    }

    toolBarHint_ = Move(label.Value());
    toolBarHint_->SetVisibility(ui::Visibility::Collapsed);
}

void TryoutGameScreen::Close() noexcept {
    FollowWorld(nullptr);
    input_.Close();
    if (view_) {
        view_->SetGameUi({});
        if (args_.viewports != nullptr) {
            args_.viewports->Hide();
        }
    }

    hint_.Reset();
    toolBarHint_.Reset();
    view_.Reset();
    postLayers_.Clear();
    hasCamera_ = false;
}

bool TryoutGameScreen::CanEject() const noexcept {
    return view_ && args_.viewports != nullptr && args_.viewports->CanEject();
}

bool TryoutGameScreen::IsEjected() const noexcept {
    return view_ && args_.viewports != nullptr && args_.viewports->IsEjected();
}

Result<void> TryoutGameScreen::Eject() noexcept {
    Optional<TryoutViewPoint> point;
    if (hasCamera_) {
        point =
            TryoutViewPoint{.location = camera_.view.location, .rotation = camera_.view.rotation};
    }

    return EjectAt(point);
}

Result<void> TryoutGameScreen::StartEjected() noexcept {
    auto ejected = EjectAt({});
    streamingView_.FinishStart();
    return ejected;
}

Result<void> TryoutGameScreen::EjectAt(const Optional<TryoutViewPoint>& point) noexcept {
    if (!CanEject()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    input_.ReleaseToEditor();
    return args_.viewports->Eject(point);
}

const ui::Element* TryoutGameScreen::SceneElement() const noexcept {
    if (!IsEjected()) {
        return view_.Get();
    }

    const auto ejected = args_.viewports->EjectedView();
    return ejected.HasValue() ? ejected->element : nullptr;
}

Optional<TryoutViewPoint> TryoutGameScreen::EjectedViewPoint() const noexcept {
    return IsEjected() ? args_.viewports->EjectedViewPoint() : Optional<TryoutViewPoint>();
}

void TryoutGameScreen::Possess() noexcept {
    if (!IsEjected()) {
        return;
    }

    args_.viewports->Possess();
    // 놓은 동안 그리지 않았다. 앞 프레임의 이력을 쓰지 않는다.
    cutPending_ = true;
    input_.FocusGameWhenShown();
    if (hint_) {
        hint_->Start();
    }
}

void TryoutGameScreen::LeaveEjected() noexcept {
    if (IsEjected()) {
        args_.viewports->Hide();
    }
}

void TryoutGameScreen::Update(GameInstanceClient& client) noexcept {
    if (!view_) {
        return;
    }

    World* world = nullptr;
    (void)client.WithInstance(
        [&world](GameInstance& instance) noexcept { world = instance.CurrentWorld(); });
    FollowWorld(world);
    ReadCamera(client);
    input_.Sync();
    ShareSceneView(client);
    if (hint_) {
        const GameViewportUi* viewport = input_.Viewport();
        hint_->Sync(viewport != nullptr && viewport->IsPlayerCursorHidden(),
                    input_.IsMouseCaptured());
    }

    if (toolBarHint_) {
        const bool captured = input_.IsMouseCaptured();
        (void)toolBarHint_->SetCaptured(captured);
        toolBarHint_->SetVisibility(captured ? ui::Visibility::HitTestInvisible
                                             : ui::Visibility::Collapsed);
    }
}

void TryoutGameScreen::DrawUi(GameInstanceClient& client, ui::UiDrawBuffer& buffer) noexcept {
    if (!view_) {
        return;
    }

    Result<void> drawn = Result<void>::Success();
    if (IsEjected()) {
        // 놓은 화면은 게임 UI를 보이지 않는다. 장면에 든 월드 위젯만 이어 그린다.
        if (const auto ejected = args_.viewports->EjectedView(); ejected.HasValue()) {
            drawn = ui_.RecordEjected(client, Camera(), view_->PixelSize(), *ejected, buffer);
        }
    } else {
        drawn = ui_.Record(client, Camera(), view_->PixelSize(), buffer);
        view_->SetGameUi(ui_.Texture());
    }

    const ErrorCode error = drawn ? ErrorCode::None : drawn.Error();
    if (error == reportedUiError_) {
        return;
    }

    reportedUiError_ = error;
    if (error != ErrorCode::None) {
        Log::Error(LogEditorFramework, "Some of the Tryout game UI could not be drawn ({Error})",
                   ErrorCodeName(error));
    }
}

void TryoutGameScreen::FollowWorld(World* world) noexcept {
    const ContextId context = world != nullptr ? world->Access().context : ContextId{};
    if (world == world_ && context == worldContext_) {
        return;
    }

    // 앞 World는 이미 부서졌을 수 있다(등록부는 주소만 견준다).
    registration_.Reset();
    world_ = world;
    worldContext_ = context;
    cutPending_ = true;
    if (view_) {
        view_->DropImage();
    }

    if (world == nullptr || views_ == nullptr) {
        return;
    }

    auto added = views_->Add(*world, *this);
    if (!added) {
        Log::Error(LogEditorFramework,
                   "The Tryout game view could not join the scene views; it shows no scene "
                   "({Error})",
                   ErrorCodeName(added.Error()));
        return;
    }

    registration_ = Move(added.Value());
}

void TryoutGameScreen::ReadCamera(GameInstanceClient& client) noexcept {
    const Result<bool> found = FindPlayerCamera(client, camera_, &postLayers_);
    // 오류는 카메라를 찾은 뒤 후처리 층을 담지 못한 것이다.
    const bool hadCamera = hasCamera_;
    hasCamera_ = !found || found.Value();
    if (hadCamera && !hasCamera_) {
        // 카메라가 없는 동안 멈춘 옛 그림을 보이지 않는다. 다시 생긴 카메라는 새 화면이다.
        view_->DropImage();
        cutPending_ = true;
    }

    const ErrorCode error = found ? ErrorCode::None : found.Error();
    if (error != reportedCameraError_) {
        reportedCameraError_ = error;
        if (error != ErrorCode::None) {
            Log::Error(LogEditorFramework,
                       "The Tryout camera post process layers could not be collected ({Error}); "
                       "the game view draws without them",
                       ErrorCodeName(error));
        }
    }

    cutPending_ = cutPending_ || (hasCamera_ && camera_.view.cameraCut);
}

void TryoutGameScreen::ShareSceneView(GameInstanceClient& client) noexcept {
    const IntVec2 size = view_->PixelSize();
    // 배치 전이거나, 카메라가 없거나, 조종을 놓아 편집 화면이 보이면 플레이어가 보는 장면이 없다.
    const bool shows = hasCamera_ && size.x > 0 && size.y > 0 && !IsEjected();
    Result<PlayerSceneView> view = shows ? MakeTryoutPlayerView(camera_, size)
                                         : Result<PlayerSceneView>::Failure(ErrorCode::NotReady);
    if (view) {
        const GameViewportUi* viewport = input_.Viewport();
        view.Value().cursorOverWorld = viewport == nullptr || viewport->IsCursorOverWorld();
    }

    (void)client.WithInstance([&view](GameInstance& instance) noexcept {
        if (instance.LocalPlayerCount() == 0) {
            return;
        }

        // 넣지 못한 시점(유한하지 않은 카메라)은 비운 것과 같다.
        const ObjectHandle player = instance.LocalPlayerAt(0);
        (void)(view ? instance.SetLocalPlayerView(player, view.Value())
                    : instance.ClearLocalPlayerView(player));
    });
}

bool TryoutGameScreen::FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept {
    // 조종을 놓은 동안에는 자리가 자기 카메라로 이 World를 그린다.
    if (!view_ || !hasCamera_ || IsEjected()) {
        return false;
    }

    const IntVec2 size = view_->PixelSize();
    const render::RenderHandle target = view_->TargetHandle();
    if (target.IsNull()) {
        return false;
    }

    FillEditorViewSettings(view);
    view.id = id;
    view.editorView = false;
    // 게임 화면은 매 프레임 이어서 갱신되므로 motion blur를 그린다(Docs/Design/Renderer 51.6.2절).
    view.realtimeUpdate = true;
    view.motionBlur = true;
    view.cameraLocation = camera_.view.location;
    view.cameraRotation = camera_.view.rotation;
    view.horizontalFov = math::DegreesToRadians(camera_.view.fov);
    view.nearPlane = ResolvePerspectiveNearClipPlane(camera_.view.perspectiveNearClipPlane);
    view.lodDistanceFactor = camera_.lodDistanceFactor;
    view.fade.overlayColor[0] = camera_.fade.r;
    view.fade.overlayColor[1] = camera_.fade.g;
    view.fade.overlayColor[2] = camera_.fade.b;
    view.fade.overlayColor[3] = camera_.fade.a;
    view.renderSize = size;
    view.bufferSize = size;
    view.outputTarget = render::RenderTextureRef{target.slot};
    view.outputTargetSize = size;
    view.frameIndex = frameIndex_++;
    view.cut = cutPending_;
    if (args_.viewports != nullptr) {
        args_.viewports->AdjustView(view);
    }

    return true;
}

Optional<TryoutShownView> TryoutGameScreen::ShownView() const noexcept {
    if (!view_ || !view_->HasImage() || !hasCamera_ || IsEjected()) {
        return {};
    }

    return TryoutShownView{.scene = view_->Texture(),
                           .ui = view_->GameUi(),
                           .camera = {.location = camera_.view.location,
                                      .rotation = camera_.view.rotation,
                                      .fovDegrees = camera_.view.fov,
                                      .size = view_->PixelSize()}};
}

Span<const PostProcessLayer> TryoutGameScreen::CameraPostProcessLayers() const noexcept {
    return postLayers_.View();
}

void TryoutGameScreen::OnSceneViewDrawn() noexcept {
    cutPending_ = false;
    if (view_) {
        view_->NoteDrawn();
    }
}

void TryoutGameScreen::OnSceneChanged() noexcept {
    // 게임 화면은 프레임마다 그린다.
}

} // namespace rocks::editor
