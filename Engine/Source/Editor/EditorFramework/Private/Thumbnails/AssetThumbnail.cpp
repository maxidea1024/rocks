#include <EditorFramework/Thumbnails/AssetThumbnail.h>

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Thumbnails/AssetThumbnailService.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Easing.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::editor {

namespace {

// 그림이 나타나는 시간과 완화 지수다(UE SAssetThumbnail — 0.25초 QuadOut).
constexpr double FadeSeconds = 0.25;
constexpr float FadeExponent = 2.0f;
// 아래 종류 색 띠의 높이다(UE AssetColorStripOverlay).
constexpr float StripHeight = 2.0f;
constexpr LinearColor Opaque{1.0f, 1.0f, 1.0f, 1.0f};

// area 안에서 size의 비율을 지키며 가장 크게 놓는다(가운데).
ui::Geometry FitInside(const ui::Geometry& area, Vec2 size) noexcept {
    const float scale = math::Min(area.size.x / size.x, area.size.y / size.y);
    const Vec2 fitted = size * scale;
    const Vec2 at = (area.size - fitted) * 0.5f;
    return area.MakeChild(fitted, {1, 0, 0, 1, at.x, at.y}, {}, {});
}

} // namespace

AssetThumbnail::AssetThumbnail(Allocator& allocator, AssetThumbnailService* service) noexcept
    : Element(allocator), service_(service) {
    SetVisibility(ui::Visibility::HitTestInvisible);
}

AssetThumbnail::~AssetThumbnail() noexcept = default;

Result<void> AssetThumbnail::Show(const AssetThumbnailContent& content) noexcept {
    const bool isSameAsset = content.asset == content_.asset && token_.IsValid();
    content_ = content;
    InvalidatePaint();
    if (isSameAsset) {
        return Result<void>::Success();
    }

    Clear();
    if (service_ == nullptr || content.asset == AssetId{}) {
        return Result<void>::Success();
    }

    auto token = service_->Request(
        content.asset,
        AssetThumbnailService::ChangeHandler::CreateLambda([this]() noexcept { TakeImage(true); }));
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    token_ = Move(token.Value());
    TakeImage(false);
    return Result<void>::Success();
}

void AssetThumbnail::Clear() noexcept {
    timer_.Reset();
    fade_ = 1.0f;
    image_ = ui::NoUiTexture;
    token_.Reset();
    InvalidatePaint();
}

void AssetThumbnail::TakeImage(bool fades) noexcept {
    const AssetThumbnailView view = service_->Find(content_.asset);
    const bool hadImage = image_ != ui::NoUiTexture;
    image_ = view.texture;
    imageSize_ = Vec2(static_cast<float>(view.width), static_cast<float>(view.height));
    // 새 내용의 그림은 앞 그림 자리에 바로 든다(깜박이지 않는다).
    if (fades && !hadImage && image_ != ui::NoUiTexture) {
        StartFade();
    }

    InvalidatePaint();
}

void AssetThumbnail::StartFade() noexcept {
    // 화면 트리 밖이면 보이지 않으므로 끝값이다.
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    fade_ = 1.0f;
    if (app == nullptr || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self,
        Delegate<void(double)>::CreateLambda([this](double delta) noexcept { StepFade(delta); }));
    if (!timer) {
        Log::Warning(LogEditorFramework, "The asset thumbnail fade timer could not start ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = Move(timer.Value());
    fade_ = 0.0f;
}

void AssetThumbnail::StepFade(double delta) noexcept {
    fade_ = math::Min(fade_ + static_cast<float>(math::Max(delta, 0.0) / FadeSeconds), 1.0f);
    InvalidatePaint();
    if (fade_ >= 1.0f) {
        timer_.Reset();
    }
}

float AssetThumbnail::ImageOpacity() const noexcept {
    return HasImage() ? math::EaseOutAlpha(fade_, FadeExponent) : 0.0f;
}

Vec2 AssetThumbnail::ComputeDesiredSize(float) const noexcept {
    return content_.icon.imageSize;
}

Result<void> AssetThumbnail::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& area = GetGeometry();
    if (area.size.x <= 0.0f || area.size.y <= 0.0f) {
        return Result<void>::Success();
    }

    const float opacity = ImageOpacity();
    Result<void> painted = Result<void>::Success();
    if (opacity < 1.0f) {
        const Vec2 icon = content_.icon.imageSize;
        const Vec2 size{math::Min(icon.x, area.size.x), math::Min(icon.y, area.size.y)};
        const Vec2 at = (area.size - size) * 0.5f;
        painted = list.TryAddBrush(area.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}),
                                   content_.icon.Resolve(list.Theme(), list.ColorContext()),
                                   LinearColor{1.0f, 1.0f, 1.0f, 1.0f - opacity}, layer);
    }

    if (painted && opacity > 0.0f && imageSize_.x > 0.0f && imageSize_.y > 0.0f) {
        ui::PaintBox image{FitInside(area, imageSize_), LinearColor{1.0f, 1.0f, 1.0f, opacity},
                           layer};
        image.resource = image_;
        painted = list.TryAddBox(image);
    }

    if (!painted || !content_.hasStrip) {
        return painted;
    }

    const float height = math::Min(StripHeight, area.size.y);
    return list.TryAddBrush(
        area.MakeChild({area.size.x, height}, {1, 0, 0, 1, 0.0f, area.size.y - height}, {}, {}),
        ui::StyleBrush::Color(content_.tint).Resolve(list.Theme(), list.ColorContext()), Opaque,
        layer);
}

} // namespace rocks::editor
