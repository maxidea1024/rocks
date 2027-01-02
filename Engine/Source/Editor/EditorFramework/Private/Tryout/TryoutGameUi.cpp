#include "TryoutGameUi.h"

#include "../Rendering/ShellSceneConnection.h"
#include "TryoutPlayerView.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWorld/EngineFontSettings.h>
#include <UiWorld/GameViewportDpiScale.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/ShowPlayerScreens.h>
#include <UiWorld/UiAssetFonts.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/World.h>

// Tryout의 게임 UI 그림이다(Docs/Design/RocksStrata 53.5a절).
namespace rocks::editor {

TryoutGameUi::TryoutGameUi(const TryoutGameUiArgs& args) noexcept : args_(args) {
}

TryoutGameUi::~TryoutGameUi() noexcept {
    Detach();
}

Result<void> TryoutGameUi::Attach(Engine& engine, GameViewportUi& viewport) noexcept {
    if (viewport_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args_.renderer == nullptr) {
        return Result<void>::Success();
    }

    auto attached = args_.laneRenderer != nullptr
                        ? viewport.AttachRenderer(*args_.laneRenderer, args_.vectorImages)
                        : viewport.AttachRenderer(*args_.renderer, args_.vectorImages);
    if (!attached) {
        return attached;
    }

    viewport_ = &viewport;
    if (auto resolved = viewport.App().SetAssetResolver(args_.assets); !resolved) {
        Detach();
        return resolved;
    }

    shaper_ = args_.shaper;
    if (args_.connection != nullptr) {
        const EngineFontSettings* const settings = FindEngineFontSettings(engine.Settings());
        const AssetManager& assets = *args_.connection->Manager();
        const ui::UiAssetKey defaultFont{DefaultGameFont(settings, assets).value};
        // 첫 글자를 쓰기 전에 읽기 시작하고, 글자가 모두 없어져도 놓지 않는다.
        if (auto held = args_.connection->GameFonts()->Acquire(defaultFont); !held) {
            Detach();
            return held;
        }

        heldFont_ = defaultFont;
        auto made = args_.connection->MakeGameTextShaper(defaultFont);
        if (!made) {
            Detach();
            return Result<void>::Failure(made.Error());
        }

        shaper_ = Move(made.Value());
        debugFont_ = EngineFontStyle(settings, EngineFontKind::Small, assets);
    }

    // 엔진이 스스로 만드는 화면(자막 등)과 월드 위젯이 이 셰이퍼를 쓴다.
    viewports_ = engine.GetSubsystem<GameViewportUiSubsystem>();
    if (viewports_ != nullptr) {
        viewports_->SetTextShaper(shaper_);
    }

    fontGeneration_ = shaper_ ? shaper_->ShapingGeneration() : 0;
    return Result<void>::Success();
}

void TryoutGameUi::Detach() noexcept {
    if (viewports_ != nullptr) {
        viewports_->SetTextShaper({});
        viewports_ = nullptr;
    }

    if (viewport_ != nullptr) {
        (void)viewport_->App().SetAssetResolver(nullptr);
        viewport_->DetachRenderer();
        viewport_ = nullptr;
    }

    shaper_.Reset();
    debugFont_ = {};
    if (!heldFont_.IsNull()) {
        args_.connection->GameFonts()->Release(heldFont_);
        heldFont_ = {};
    }

    if (!texture_.IsNull()) {
        args_.renderer->ReleaseTexture(texture_);
        texture_ = {};
    }

    width_ = 0;
    height_ = 0;
    world_ = nullptr;
    worldContext_ = {};
    worldTextStale_ = false;
    worldGlyphsStale_ = false;
    drawn_ = false;
}

void TryoutGameUi::ReleaseWorld(World& world) noexcept {
    if (auto* widgets = world.GetSubsystem<ui::WorldWidgetSubsystem>(); widgets != nullptr) {
        widgets->DetachRenderer();
    }

    if (world_ == &world) {
        world_ = nullptr;
        worldContext_ = {};
    }
}

void TryoutGameUi::SyncFont(World* world) noexcept {
    if (shaper_ && shaper_->ShapingGeneration() != fontGeneration_) {
        fontGeneration_ = shaper_->ShapingGeneration();
        viewport_->App().InvalidateTextShaping();
        worldTextStale_ = true;
    }

    // 월드 위젯은 화면마다 Application이 따로다. World를 얻지 못한 프레임이면 다음에 전한다.
    auto* widgets = worldTextStale_ && world != nullptr
                        ? world->GetSubsystem<ui::WorldWidgetSubsystem>()
                        : nullptr;
    if (widgets != nullptr) {
        widgets->InvalidateTextShaping();
        worldTextStale_ = false;
    }
}

void TryoutGameUi::InvalidateGlyphs() noexcept {
    if (viewport_ != nullptr) {
        viewport_->InvalidateSurfaces();
        worldGlyphsStale_ = true;
    }
}

bool TryoutGameUi::IsLoadingFonts() const noexcept {
    return args_.connection != nullptr && args_.connection->GameFonts()->IsLoading();
}

void TryoutGameUi::NoteTexturesUploaded(uint64 beforeUpload) noexcept {
    if (viewport_ != nullptr) {
        viewport_->AdvanceTextureContentSeen(beforeUpload);
    }

    auto* widgets = world_ != nullptr ? world_->GetSubsystem<ui::WorldWidgetSubsystem>() : nullptr;
    if (widgets != nullptr) {
        widgets->AdvanceTextureContentSeen(beforeUpload);
    }
}

Result<void> TryoutGameUi::FitTexture(uint32 width, uint32 height) noexcept {
    if (!texture_.IsNull() && width_ == width && height_ == height) {
        return Result<void>::Success();
    }

    if (texture_.IsNull()) {
        // 투명 바탕에 그려 알파가 이미 곱해져 있다. 창과 같은 감마 공간에서 섞는다(UiToolkit
        // 53.8절 3항).
        auto created = args_.renderer->CreateRenderTarget(
            width, height, ui::UiTextureSampling::Premultiplied, ui::UiTargetBlendSpace::Gamma);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        texture_ = created.Value();
    } else if (auto resized = args_.renderer->ResizeRenderTarget(texture_, width, height);
               !resized) {
        return resized;
    }

    width_ = width;
    height_ = height;
    return Result<void>::Success();
}

Result<void> TryoutGameUi::FollowWorld(World* world) noexcept {
    const ContextId context = world != nullptr ? world->Access().context : ContextId{};
    if (world == world_ && context == worldContext_) {
        return Result<void>::Success();
    }

    // 앞 World는 끝나며 스스로 떨어졌다. 달지 못했으면 다음 그리기에서 다시 단다.
    auto* widgets = world != nullptr ? world->GetSubsystem<ui::WorldWidgetSubsystem>() : nullptr;
    if (widgets != nullptr) {
        if (auto attached = widgets->AttachViewport(*viewport_); !attached) {
            return attached;
        }
    }

    world_ = world;
    worldContext_ = context;
    return Result<void>::Success();
}

Result<void> TryoutGameUi::SetPlayerView(ui::WorldWidgetSubsystem& widgets,
                                         const PlayerCamera* camera, IntVec2 size) noexcept {
    if (camera == nullptr) {
        widgets.ClearPlayerView(0);
        return Result<void>::Success();
    }

    const Result<PlayerSceneView> scene = MakeTryoutPlayerView(*camera, size);
    ui::WorldWidgetPlayerView view;
    if (scene) {
        static_cast<PlayerSceneView&>(view) = scene.Value();
    }

    Result<void> set =
        scene ? widgets.SetPlayerView(0, view) : Result<void>::Failure(scene.Error());
    if (!set) {
        widgets.ClearPlayerView(0);
    }

    return set;
}

Result<void> TryoutGameUi::PlaceWorldContent(World* world, const PlayerCamera* camera,
                                             IntVec2 size) noexcept {
    auto* widgets = world != nullptr ? world->GetSubsystem<ui::WorldWidgetSubsystem>() : nullptr;
    Result<void> first = Result<void>::Success();
    const auto note = [&first](const Result<void>& done) noexcept {
        if (first && !done) {
            first = Result<void>::Failure(done.Error());
        }
    };
    note(FollowWorld(world));
    bool placed = false;
    if (widgets != nullptr) {
        widgets->ClearObserverView();
        const Result<void> set = SetPlayerView(*widgets, camera, size);
        placed = camera != nullptr && set.IsOk();
        note(set);
        const Result<uint32> shown = widgets->PlaceScreenWidgets();
        note(shown ? Result<void>::Success() : Result<void>::Failure(shown.Error()));
    }

    // 시점을 정하지 못했으면 앞 프레임에 그린 것을 지운다.
    note(ui::ShowPlayerScreens(placed ? world : nullptr, *viewport_, shaper_, debugFont_));
    return first;
}

Result<void> TryoutGameUi::DrawWorldWidgets(World* world, ui::UiDrawBuffer& buffer) noexcept {
    auto* widgets = world != nullptr ? world->GetSubsystem<ui::WorldWidgetSubsystem>() : nullptr;
    if (widgets == nullptr) {
        return Result<void>::Success();
    }

    if (widgets->Renderer() == nullptr) {
        // 장면과 같은 렌더 lane의 렌더러라야 면이 장면에 들어간다.
        auto attached = args_.laneRenderer != nullptr ? widgets->AttachRenderer(*args_.laneRenderer)
                                                      : widgets->AttachRenderer(*args_.renderer);
        if (!attached) {
            return attached;
        }
    }

    if (worldGlyphsStale_) {
        widgets->InvalidateSurfaces();
        worldGlyphsStale_ = false;
    }

    // 위젯 하나의 실패는 Draw가 그 위젯만 빼고 알린다.
    const Result<uint32> drawn = widgets->Draw(++worldFrame_, buffer);
    return drawn ? Result<void>::Success() : Result<void>::Failure(drawn.Error());
}

Result<void> TryoutGameUi::Record(GameInstanceClient& client, const PlayerCamera* camera,
                                  IntVec2 size, ui::UiDrawBuffer& buffer) noexcept {
    if (viewport_ == nullptr || size.x <= 0 || size.y <= 0) {
        return Result<void>::Success();
    }

    drawn_ = false;
    const uint32 width = static_cast<uint32>(size.x);
    const uint32 height = static_cast<uint32>(size.y);
    if (auto fitted = FitTexture(width, height); !fitted) {
        return fitted;
    }

    if (auto resized = viewport_->Resize(width, height, GameViewportDpiScale(width, height));
        !resized) {
        return resized;
    }

    World* world = nullptr;
    (void)client.WithInstance(
        [&world](GameInstance& instance) noexcept { world = instance.CurrentWorld(); });
    SyncFont(world);
    // 글자 하나를 놓지 못해도 나머지 UI는 그린다.
    const Result<void> content = PlaceWorldContent(world, camera, size);
    const Result<void> surfaces = DrawWorldWidgets(world, buffer);
    if (auto recorded = viewport_->RecordToTexture(texture_, buffer); !recorded) {
        return recorded;
    }

    drawn_ = true;
    const ErrorCode error = content ? surfaces.Error() : content.Error();
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

Result<void> TryoutGameUi::RecordEjected(GameInstanceClient& client, const PlayerCamera* camera,
                                         IntVec2 size, const TryoutEjectedView& ejected,
                                         ui::UiDrawBuffer& buffer) noexcept {
    if (viewport_ == nullptr) {
        return Result<void>::Success();
    }

    World* world = nullptr;
    (void)client.WithInstance(
        [&world](GameInstance& instance) noexcept { world = instance.CurrentWorld(); });
    SyncFont(world);
    Result<void> followed = FollowWorld(world);
    auto* widgets = world != nullptr ? world->GetSubsystem<ui::WorldWidgetSubsystem>() : nullptr;
    if (widgets == nullptr) {
        return followed;
    }

    // 게임은 계속 돌며 플레이어의 시점으로 위젯을 가리킨다. 편집 카메라는 무엇이 보이는지에만 쓴다.
    const Result<void> player =
        size.x > 0 && size.y > 0 ? SetPlayerView(*widgets, camera, size) : Result<void>::Success();
    ui::WorldWidgetPlayerView view;
    view.viewProjection = ejected.viewProjection;
    view.origin = ejected.location;
    view.rectSize = Vec2(static_cast<float>(ejected.size.x), static_cast<float>(ejected.size.y));
    const Result<void> observed = widgets->SetObserverView(view);
    const Result<void> surfaces = DrawWorldWidgets(world, buffer);
    for (const ErrorCode error :
         {followed.Error(), player.Error(), observed.Error(), surfaces.Error()}) {
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
