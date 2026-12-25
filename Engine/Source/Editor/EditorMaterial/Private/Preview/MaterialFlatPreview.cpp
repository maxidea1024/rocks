#include "MaterialFlatPreview.h"

#include "MaterialEditorPreferences.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PlatformWindow/RemoteSession.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::editor {

namespace {

// 배율 글의 불투명도는 1.25에서 0.5로 고르게 줄고 1에서 잘린다(UE GetZoomTextColorAndOpacity).
constexpr float FlatZoomStartOpacity = 1.25f;
constexpr float FlatZoomRestOpacity = 0.5f;

} // namespace

Result<SharedPtr<MaterialFlatPreview>>
MaterialFlatPreview::Create(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                            MaterialEditorPreferences& preferences,
                            MaterialFlatServices&& services) noexcept {
    if (!services.CanDraw() || !shaper) {
        return Result<SharedPtr<MaterialFlatPreview>>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<MaterialFlatPreview>::TryMake(allocator, allocator, shaper, preferences,
                                                        Move(services));
    if (!made) {
        return made;
    }

    if (auto built = made.Value()->Build(made.Value()); !built) {
        return Result<SharedPtr<MaterialFlatPreview>>::Failure(built.Error());
    }

    return made;
}

MaterialFlatPreview::MaterialFlatPreview(Allocator& allocator,
                                         const SharedPtr<ui::TextShaper>& shaper,
                                         MaterialEditorPreferences& preferences,
                                         MaterialFlatServices&& services) noexcept
    : allocator_(allocator), shaper_(shaper), preferences_(&preferences), services_(Move(services)),
      isRealtime_(!platform::IsRemoteSession()) {
}

MaterialFlatPreview::~MaterialFlatPreview() noexcept {
    Release();
}

Result<void> MaterialFlatPreview::Build(const SharedPtr<MaterialFlatPreview>& self) noexcept {
    ui::UiRenderer& renderer = *services_.renderer;
    auto view = SharedPtr<MaterialFlatView>::TryMake(allocator_, allocator_, renderer);
    auto image = UniquePtr<MaterialFlatImage>::TryMake(allocator_, allocator_, services_.materials,
                                                       services_.textures, renderer);
    if (!view || !image) {
        return Result<void>::Failure(!view ? view.Error() : image.Error());
    }

    image_ = Move(image.Value());
    view_ = Move(view.Value());
    const WeakPtr<MaterialFlatPreview> weak(self);
    if (auto ready = view_->Initialize(
            ui::MenuAnchor::MenuFactory::CreateLambda(
                [weak]() noexcept -> Result<SharedPtr<ui::Element>> {
                    const SharedPtr<MaterialFlatPreview> shown = weak.Lock();
                    return shown ? shown->MakeContextMenu(shown)
                                 : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
                }),
            Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<MaterialFlatPreview> shown = weak.Lock()) {
                    shown->fadeSeconds_ = 0.0;
                }
            }));
        !ready) {
        return ready;
    }

    const MaterialEditorSettings& settings = preferences_->Values();
    view_->SetImageSize({settings.flatPreviewWidth, settings.flatPreviewHeight});
    look_.background = settings.flatBackground;
    look_.showsBorder = settings.flatShowsBorder;
    UpdateLook();
    if (auto built = toolBar_.Build(allocator_, shaper_, weak); !built) {
        return built;
    }

    toolBar_.Update(*this);
    return Result<void>::Success();
}

void MaterialFlatPreview::Release() noexcept {
    preferences_ = nullptr;
    services_.openSettings = {};
    if (view_) {
        // 브러시를 놓은 뒤에야 텍스처를 놓을 수 있다.
        view_->Release();
    }

    image_.Reset();
    services_.materials.Reset();
    services_.textures.Reset();
}

Result<SharedPtr<ui::Element>>
MaterialFlatPreview::MakeContextMenu(const SharedPtr<MaterialFlatPreview>& self) noexcept {
    ui::MenuAnchor* anchor = view_->ContextMenu();
    if (preferences_ == nullptr || anchor == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *view_, shaper_, *anchor);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), anchor);
    if (auto filled = FillMaterialFlatMenu(menu, self, true); !filled) {
        return Result<SharedPtr<ui::Element>>::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

void MaterialFlatPreview::Show(AssetId asset) noexcept {
    if (!image_ || image_->Asset() == asset) {
        return;
    }

    image_->Show(asset);
    view_->SetBrush({});
    image_->ReleaseRetired();
}

void MaterialFlatPreview::Update(double seconds) noexcept {
    if (!image_) {
        return;
    }

    if (image_->Update()) {
        view_->SetBrush(image_->Brush());
    }

    image_->ReleaseRetired();
    UpdateLook();
    if (fadeSeconds_ < MaterialFlatFadeSeconds) {
        fadeSeconds_ += seconds;
    }

    toolBar_.Update(*this);
    // 시간에 따라 달라지는 머티리얼이 움직인다. 화면이 가려지면 그리지 않으므로 멈춘다.
    if (view_->TakePainted() && isRealtime_ && image_->Brush()) {
        view_->InvalidatePaint();
    }
}

bool MaterialFlatPreview::NeedsFrames() const noexcept {
    return image_ && !image_->Asset().IsNull() &&
           (image_->IsWaiting() || fadeSeconds_ < MaterialFlatFadeSeconds ||
            (isRealtime_ && view_->IsPainted() && image_->Brush()));
}

void MaterialFlatPreview::UpdateLook() noexcept {
    const MaterialEditorSettings& settings = preferences_->Values();
    look_.backgroundColor = settings.flatBackgroundColor;
    look_.checkerColors = {settings.flatCheckerColorOne, settings.flatCheckerColorTwo};
    look_.checkerSize =
        math::Clamp(settings.flatCheckerSize, MaterialCheckerMinSize, MaterialCheckerMaxSize);
    look_.borderColor = settings.flatBorderColor;
    view_->SetLook(look_);
}

void MaterialFlatPreview::SetImageSize(IntVec2 size) noexcept {
    view_->SetImageSize(size);
}

void MaterialFlatPreview::SetBackground(MaterialPreviewBackground background) noexcept {
    if (preferences_ == nullptr) {
        return;
    }

    // 저장하지 못한 까닭은 preferences가 남긴다.
    (void)preferences_->SetFlatBackground(background);
    ShowLook(background, look_.showsBorder);
}

void MaterialFlatPreview::ShowBorder(bool isShown) noexcept {
    if (preferences_ == nullptr) {
        return;
    }

    (void)preferences_->SetFlatBorder(isShown);
    ShowLook(look_.background, isShown);
}

void MaterialFlatPreview::ShowLook(MaterialPreviewBackground background,
                                   bool showsBorder) noexcept {
    if (preferences_ == nullptr) {
        return;
    }

    look_.background = background;
    look_.showsBorder = showsBorder;
    UpdateLook();
}

void MaterialFlatPreview::ZoomToActual() noexcept {
    view_->ResetZoom();
}

float MaterialFlatPreview::ZoomTextOpacity() const noexcept {
    const float spent = static_cast<float>(math::Min(fadeSeconds_ / MaterialFlatFadeSeconds, 1.0));
    return math::Min(FlatZoomStartOpacity - (FlatZoomStartOpacity - FlatZoomRestOpacity) * spent,
                     1.0f);
}

void MaterialFlatPreview::OpenSettings() noexcept {
    services_.openSettings.ExecuteIfBound();
}

} // namespace rocks::editor
