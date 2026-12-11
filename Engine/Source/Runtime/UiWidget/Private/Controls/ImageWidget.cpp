#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Controls/ImageWidget.h>
#include <Core/Move.h>
#include <UiCore/UiAssetKey.h>
#include <UiFramework/Controls/Image.h>

namespace rocks::ui {

ImageWidget::ImageWidget(Allocator& allocator) noexcept : resource_(allocator) {
}

Result<SharedPtr<Element>> ImageWidget::BuildElement(ObjectRegistry& objects) noexcept {
    auto& allocator = objects.ObjectAllocator();
    return MakeWidgetElement<Image>(allocator);
}

Result<void> ImageWidget::SetResource(AssetId asset) noexcept {
    if (resource_.asset == asset && resource_.objectPath.ByteCount() == 0) {
        return Result<void>::Success();
    }

    if (auto set = resource_.TryAssign(asset, ""); !set) {
        return set;
    }

    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Result<SharedPtr<MaterialBrush>> ImageWidget::GetDynamicMaterial() noexcept {
    using ResultType = Result<SharedPtr<MaterialBrush>>;
    auto live = CachedElement();
    DropStaleDynamicMaterial(live.Get());
    if (materialBrush_) {
        return ResultType::Success(materialBrush_);
    }

    // 화면에 없으면 lease가 없다(붙을 때 읽는다).
    if (!live) {
        return ResultType::Failure(ErrorCode::NotReady);
    }

    auto& image = StaticElementCast<Image>(*live);
    auto made = image.GetDynamicMaterial();
    if (!made) {
        return made;
    }

    // 요소가 사용자 brush를 쥐었으면 그것이다(에셋 몫 표시를 붙이지 않는다).
    if (!image.HoldsAssetMaterial()) {
        materialBrush_ = made.Value();
        brush_.material = materialBrush_->Id();
        dynamicAsset_ = AssetId{};
        dynamicLease_.Release();
        return made;
    }

    // 요소 밖에서 인스턴스를 보관하므로 같은 키 lease를 함께 쥔다(요소가 키를 옮기거나 다시
    // 지어져도 칸 텍스처가 풀리지 않는다 — UiAssetResolver::CreateDynamicMaterial 수명 계약).
    auto lease = image.AcquireShownAssetLease();
    if (!lease) {
        return ResultType::Failure(lease.Error());
    }

    dynamicLease_ = Move(lease.Value());
    materialBrush_ = made.Value();
    brush_.material = materialBrush_->Id();
    dynamicAsset_ = resource_.asset;
    return made;
}

Result<void> ImageWidget::SetImageSize(Vec2 value) noexcept {
    if (!value.IsFinite() || value.x < 0 || value.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    imageSize_ = value;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Result<void> ImageWidget::SetTint(LinearColor tint) noexcept {
    if (!tint.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    tint_ = tint;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Vec2 ImageWidget::ImageSize() const noexcept {
    return imageSize_;
}

Brush ImageWidget::GetBrush() const noexcept {
    auto result = brush_;
    result.imageSize = imageSize_;
    result.tint = tint_;
    return result;
}

LinearColor ImageWidget::Tint() const noexcept {
    return tint_;
}

void ImageWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    DropStaleDynamicMaterial(&element);
    auto& native = StaticElementCast<Image>(element);
    report.Check("imageSize/tint", native.SetBrush(GetBrush()));
    native.SetAssetBrush(UiAssetKey{resource_.asset.value});
    // 요소도 소유를 함께 쥔다(렌더러가 죽은 brush 검사는 요소가 한다 — 41.12절 6항). 에셋에서 만든
    // 인스턴스는 키를 옮길 때 요소가 놓도록 에셋 몫으로 넣는다(41.16절 9항).
    if (materialBrush_ && !dynamicAsset_.IsNull()) {
        native.AdoptAssetMaterial(materialBrush_);
    } else if (materialBrush_) {
        native.SetMaterialBrush(materialBrush_);
    }
}

Result<void> ImageWidget::SetBrush(const Brush& brush) noexcept {
    if (!brush.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (materialBrush_ && brush.material != materialBrush_->Id()) {
        // 인스턴스를 lease보다 먼저 놓는다.
        materialBrush_.Reset();
        dynamicAsset_ = AssetId{};
        dynamicLease_.Release();
    }

    brush_ = brush;
    tint_ = brush.tint;
    return SetImageSize(brush.imageSize);
}

void ImageWidget::SetMaterialBrush(SharedPtr<MaterialBrush> brush) noexcept {
    // null은 쥔 MaterialBrush의 머티리얼만 뗀다(정적 머티리얼은 그대로 — 41.12절 7항).
    if (brush) {
        brush_.material = brush->Id();
    } else if (materialBrush_) {
        brush_.material = NoUiMaterial;
    }

    materialBrush_ = Move(brush);
    dynamicAsset_ = AssetId{};
    if (auto live = CachedElement()) {
        auto& native = StaticElementCast<Image>(*live);
        // 요소가 쥔 것도 바꾼다(null이면 요소도 뗀다 — brush를 넣기 전에 놓아야 SetBrush가 옛 id를
        // 다시 붙이지 않는다).
        native.SetMaterialBrush(materialBrush_);
        ReapplyProperties(*live);
    }

    // 요소도 앞 인스턴스를 놓은 뒤에 lease를 놓는다.
    dynamicLease_.Release();
}

const SharedPtr<MaterialBrush>& ImageWidget::GetMaterialBrush() const noexcept {
    return materialBrush_;
}

SharedPtr<MaterialBrush> ImageWidget::AnimatedMaterial() const noexcept {
    // 놓인 에셋 인스턴스에는 값을 넣지 않는다(41.16절 9항).
    if (IsDynamicMaterialStale(CachedElement().Get())) {
        return {};
    }

    return materialBrush_;
}

bool ImageWidget::IsDynamicMaterialStale(const Element* element) const noexcept {
    if (!materialBrush_ || dynamicAsset_.IsNull() || dynamicAsset_ == resource_.asset) {
        return false;
    }

    // 요소가 없으면 새 요소는 새 키로 시작한다. 요소가 아직 쥐었으면 새 키를 읽는 중이다(앞 그림).
    if (element == nullptr) {
        return true;
    }

    return static_cast<const Image&>(*element).GetMaterialBrush().Get() != materialBrush_.Get();
}

void ImageWidget::DropStaleDynamicMaterial(const Element* element) noexcept {
    if (!IsDynamicMaterialStale(element)) {
        return;
    }

    materialBrush_.Reset();
    brush_.material = NoUiMaterial;
    dynamicAsset_ = AssetId{};
    dynamicLease_.Release();
}

} // namespace rocks::ui
