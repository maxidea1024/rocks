#include "TryoutGameUi.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <Gameplay/Camera/PlayerCamera.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWorld/GameViewportDpiScale.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/ShowDebugTexts.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/World.h>

// Tryout의 게임 UI 그림이다(Docs/Design/RocksStrata 53.5a절).
namespace rocks::editor {

namespace {

// 카메라가 가까운 평면을 정하지 않았을 때다(ViewDesc::nearPlane 기본과 같다 — cm).
constexpr double DefaultNearPlane = 10.0;

// 플레이어 카메라가 size 크기의 화면에 투영하는 시점이다. 게임 장면의 view와 같은 규칙이다.
Result<ui::WorldWidgetPlayerView> MakePlayerView(const PlayerCamera& camera,
                                                 IntVec2 size) noexcept {
    const double nearPlane = camera.view.perspectiveNearClipPlane > 0.0
                                 ? camera.view.perspectiveNearClipPlane
                                 : DefaultNearPlane;
    const Result<Mat4d> projection =
        TryMakePerspective(math::DegreesToRadians(camera.view.fov) * 0.5,
                           static_cast<double>(size.x), static_cast<double>(size.y), nearPlane);
    if (!projection) {
        return Result<ui::WorldWidgetPlayerView>::Failure(projection.Error());
    }

    ui::WorldWidgetPlayerView view;
    view.viewProjection = Mat4d::Translation(Vec3d() - camera.view.location) *
                          MakeViewRotation(camera.view.rotation) * projection.Value();
    view.origin = camera.view.location;
    view.rectSize = Vec2(static_cast<float>(size.x), static_cast<float>(size.y));
    return Result<ui::WorldWidgetPlayerView>::Success(view);
}

} // namespace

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

    if (auto attached = viewport.AttachRenderer(*args_.renderer, args_.vectorImages); !attached) {
        return attached;
    }

    viewport_ = &viewport;
    if (auto resolved = viewport.App().SetAssetResolver(args_.assets); !resolved) {
        Detach();
        return resolved;
    }

    // 엔진이 스스로 만드는 화면(자막 등)과 월드 위젯이 이 셰이퍼를 쓴다.
    viewports_ = engine.GetSubsystem<GameViewportUiSubsystem>();
    if (viewports_ != nullptr) {
        viewports_->SetTextShaper(args_.shaper);
    }

    fontGeneration_ = args_.font != nullptr ? args_.font->ShapingGeneration() : 0;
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

    if (!texture_.IsNull()) {
        args_.renderer->ReleaseTexture(texture_);
        texture_ = {};
    }

    width_ = 0;
    height_ = 0;
    world_ = nullptr;
    worldContext_ = {};
    drawn_ = false;
}

void TryoutGameUi::SyncFont() noexcept {
    if (args_.font == nullptr || args_.font->ShapingGeneration() == fontGeneration_) {
        return;
    }

    fontGeneration_ = args_.font->ShapingGeneration();
    viewport_->App().InvalidateTextShaping();
}

void TryoutGameUi::InvalidateGlyphs() noexcept {
    if (viewport_ != nullptr) {
        viewport_->InvalidateSurfaces();
    }
}

void TryoutGameUi::NoteTexturesUploaded(uint64 beforeUpload) noexcept {
    if (viewport_ != nullptr) {
        viewport_->AdvanceTextureContentSeen(beforeUpload);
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

Result<void> TryoutGameUi::PlaceWorldContent(World* world, const PlayerCamera* camera,
                                             IntVec2 size) noexcept {
    auto* widgets = world != nullptr ? world->GetSubsystem<ui::WorldWidgetSubsystem>() : nullptr;
    const ContextId context = world != nullptr ? world->Access().context : ContextId{};
    Result<void> first = Result<void>::Success();
    const auto note = [&first](const Result<void>& done) noexcept {
        if (first && !done) {
            first = Result<void>::Failure(done.Error());
        }
    };
    if (world != world_ || !(context == worldContext_)) {
        // 앞 World가 부서지며 스스로 떨어졌다. 달지 못했으면 다음 그리기에서 다시 단다.
        const Result<void> attached =
            widgets != nullptr ? widgets->AttachViewport(*viewport_) : Result<void>::Success();
        note(attached);
        if (attached) {
            world_ = world;
            worldContext_ = context;
        }
    }

    bool placed = false;
    if (widgets != nullptr && camera != nullptr) {
        const Result<ui::WorldWidgetPlayerView> view = MakePlayerView(*camera, size);
        const Result<void> set =
            view ? widgets->SetPlayerView(0, view.Value()) : Result<void>::Failure(view.Error());
        placed = set.IsOk();
        note(set);
    }

    if (widgets != nullptr) {
        if (!placed) {
            widgets->ClearPlayerView(0);
        }

        const Result<uint32> shown = widgets->PlaceScreenWidgets();
        note(shown ? Result<void>::Success() : Result<void>::Failure(shown.Error()));
    }

    // 시점을 정하지 못했으면 앞 프레임의 글자를 지운다.
    note(ui::ShowDebugTexts(placed ? world : nullptr, *viewport_, args_.shaper));
    return first;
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

    SyncFont();
    World* world = nullptr;
    (void)client.WithInstance(
        [&world](GameInstance& instance) noexcept { world = instance.CurrentWorld(); });
    // 글자 하나를 놓지 못해도 나머지 UI는 그린다.
    const Result<void> content = PlaceWorldContent(world, camera, size);
    if (auto recorded = viewport_->RecordToTexture(texture_, buffer); !recorded) {
        return recorded;
    }

    drawn_ = true;
    return content ? Result<void>::Success() : Result<void>::Failure(content.Error());
}

} // namespace rocks::editor
