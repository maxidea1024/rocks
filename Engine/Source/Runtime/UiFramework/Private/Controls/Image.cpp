#include <UiFramework/Controls/Image.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <UiCore/UiHostServices.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogImage{"UiFramework.Image"};

} // namespace

Image::Image(Allocator& allocator) noexcept : Element(allocator) {
    brush_.mode = BrushMode::None;
    SetVisibility(Visibility::SelfHitTestInvisible);
}

Result<void> Image::SetBrush(const Brush& brush) noexcept {
    if (!brush.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (materialBrush_ && brush.material != materialBrush_->Id()) {
        materialBrush_.Reset();
        assetMaterial_ = false;
    }

    if (brush_ == brush) {
        return Result<void>::Success();
    }

    const Vec2 previous = ComputeDesiredSize(1);
    brush_ = brush;
    if (previous != ComputeDesiredSize(1)) {
        InvalidateLayout();
    } else {
        InvalidatePaint();
    }

    return Result<void>::Success();
}

void Image::SetMaterialBrush(SharedPtr<MaterialBrush> brush) noexcept {
    // 같은 brush면 아무것도 하지 않는다(죽은 렌더러 경고를 다시 찍지 않는다).
    if (brush.Get() == materialBrush_.Get()) {
        return;
    }

    // null은 쥔 MaterialBrush의 머티리얼만 뗀다(정적 머티리얼은 그대로 — 41.12절 7항).
    const bool held = static_cast<bool>(materialBrush_);
    const UiMaterialId material = brush ? brush->Id() : (held ? NoUiMaterial : brush_.material);
    materialBrush_ = Move(brush);
    assetMaterial_ = false;
    deadBrushReported_ = false;
    if (brush_.material != material) {
        brush_.material = material;
        InvalidatePaint();
    }
}

void Image::SetAssetBrush(UiAssetKey key) noexcept {
    if (key == assetKey_) {
        return;
    }

    assetKey_ = key;
    assetProblemReported_ = false;
    if (key.IsNull()) {
        loadingLease_.Release();
        shownLease_.Release();
        DropAssetMaterial();
        InvalidateLayout();
        return;
    }

    // 읽던 lease는 앞 키 것이다(앞 그림의 키로 되돌아오면 그것만 놓인다). 되돌아온 그림의 lease도
    // 해석기가 바뀌었거나 죽었을 수 있어 다시 맞춘다(멱등).
    loadingLease_.Release();
    SyncAssetLease(FindUiHostServices(), false);
    PromoteLoadingLease();
    // 다음 측정의 ApplyStyles가 다시 맞추고, 얻지 못했으면 그때 알린다.
    InvalidateStyles();
}

UiAssetState Image::GetAssetState() const noexcept {
    return shownLease_.Find();
}

Result<SharedPtr<MaterialBrush>> Image::GetDynamicMaterial() noexcept {
    using ResultType = Result<SharedPtr<MaterialBrush>>;
    if (materialBrush_) {
        return ResultType::Success(materialBrush_);
    }

    if (assetKey_.IsNull()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 바꾼 키가 아직 읽는 중이면 앞 에셋으로 만들지 않는다(옮길 때 놓인다).
    if (loadingLease_.IsHeld()) {
        return ResultType::Failure(ErrorCode::NotReady);
    }

    if (!shownLease_.IsHeld()) {
        return ResultType::Failure(ErrorCode::NotFound);
    }

    if (!shownLease_.IsResolverAlive()) {
        return ResultType::Failure(ErrorCode::Destroyed);
    }

    auto made = shownLease_.Resolver()->CreateDynamicMaterial(shownLease_.Key());
    if (!made) {
        return made;
    }

    SetMaterialBrush(made.Value());
    assetMaterial_ = true;
    return made;
}

Result<UiAssetLease> Image::AcquireShownAssetLease() const noexcept {
    if (!shownLease_.IsHeld()) {
        return Result<UiAssetLease>::Failure(ErrorCode::NotFound);
    }

    if (!shownLease_.IsResolverAlive()) {
        return Result<UiAssetLease>::Failure(ErrorCode::Destroyed);
    }

    return shownLease_.Resolver()->Acquire(shownLease_.Key());
}

void Image::AdoptAssetMaterial(SharedPtr<MaterialBrush> brush) noexcept {
    if (brush.Get() == materialBrush_.Get()) {
        return;
    }

    const bool adopted = static_cast<bool>(brush);
    SetMaterialBrush(Move(brush));
    assetMaterial_ = adopted;
}

void Image::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    // 해석기를 늦게 달았거나 바꿨으면 여기서 다시 얻고, 해석기 revision이 바뀌어 다시 측정할 때
    // 바꾼 키를 옮긴다(41.16절 3·8항).
    SyncAssetLease(&host, true);
    PromoteLoadingLease();
}

void Image::OnUiHostServicesChanged() noexcept {
    Element::OnUiHostServicesChanged();
    SyncAssetLease(FindUiHostServices(), false);
    PromoteLoadingLease();
}

void Image::SyncAssetLease(const UiHostServices* host, bool report) noexcept {
    if (assetKey_.IsNull() || !host) {
        return;
    }

    UiAssetResolver* resolver = host->AssetResolver();
    if (!resolver) {
        // 지금 키를 그리는 lease가 있으면 그대로 그린다(호스트가 해석기를 떼는 종료 과정 — 4항).
        // 앞 키 그림만 있으면 새 키를 읽을 수 없다는 것을 알린다.
        const bool drawingKey = shownLease_.IsHeld() && shownLease_.Key() == assetKey_;
        if (report && !drawingKey && !assetProblemReported_) {
            assetProblemReported_ = true;
            Log::Warning(LogImage,
                         "Image asset brush {Key} has no asset resolver on its host; drawing "
                         "nothing until one is attached",
                         assetKey_.id);
        }

        return;
    }

    // 지금 키의 lease다(바꾼 키를 읽는 중이면 그것, 아니면 같은 키를 그리는 lease).
    UiAssetLease* current = nullptr;
    if (loadingLease_.IsHeld()) {
        current = &loadingLease_;
    } else if (shownLease_.IsHeld() && shownLease_.Key() == assetKey_) {
        current = &shownLease_;
    }

    // 같은 해석기의 살아 있는 lease면 그대로 둔다(멱등 — 다시 붙거나 팝업으로 감싸져도).
    if (current && current->Resolver() == resolver && current->IsResolverAlive()) {
        return;
    }

    auto acquired = resolver->Acquire(assetKey_);
    if (!acquired) {
        if (report && !assetProblemReported_) {
            assetProblemReported_ = true;
            Log::Warning(LogImage, "Image asset brush {Key} could not acquire a lease: {Error}",
                         assetKey_.id, acquired.Error());
        }

        return;
    }

    assetProblemReported_ = false;
    if (shownLease_.IsHeld() && shownLease_.IsResolverAlive() && current != &loadingLease_) {
        // 앞 그림(앞 키, 또는 같은 키의 옛 해석기)을 유지하며 읽는다 — 새것이 Ready·Failed가 되면
        // 옮긴다(키를 바꿀 때와 같은 규칙).
        loadingLease_ = Move(acquired.Value());
    } else if (current) {
        // 읽던 lease·죽은 해석기의 그림 lease는 새것을 얻은 뒤 놓는다.
        *current = Move(acquired.Value());
    } else {
        shownLease_ = Move(acquired.Value());
    }
}

void Image::PromoteLoadingLease() noexcept {
    if (!loadingLease_.IsHeld()) {
        return;
    }

    // 앞 그림이 살아 있고 새 키가 아직 읽는 중이면 앞 것을 유지한다.
    if (shownLease_.IsResolverAlive() && loadingLease_.Find().status == UiAssetStatus::Loading) {
        return;
    }

    // 앞 에셋에서 만든 동적 머티리얼은 해제될 텍스처 칸을 쥐므로 lease보다 먼저 놓는다(41.16절
    // 8항 — 칸 Missing 갱신이 쓸모없이 나가지 않게).
    DropAssetMaterial();
    shownLease_ = Move(loadingLease_);
    InvalidateLayout();
}

void Image::DropAssetMaterial() noexcept {
    if (assetMaterial_) {
        SetMaterialBrush({});
    }
}

bool Image::ResolveBrush(Brush& out) const noexcept {
    out = brush_;
    if (assetKey_.IsNull()) {
        return true;
    }

    const UiAssetState state = shownLease_.Find();
    if (state.status != UiAssetStatus::Ready) {
        return false;
    }

    // 에셋 brush의 None은 Image로 그린다(크기·그리기가 0이 되지 않게).
    if (out.mode == BrushMode::None) {
        out.mode = BrushMode::Image;
    }

    switch (state.kind) {
    case UiAssetKind::Texture:
        out.resource = state.texture;
        if (out.imageSize == Vec2{}) {
            out.imageSize = state.size;
        }

        return true;
    case UiAssetKind::Material:
        // SetMaterialBrush·GetDynamicMaterial의 동적 머티리얼이 먼저다.
        if (out.material == NoUiMaterial) {
            out.material = state.material;
        }

        return true;
    case UiAssetKind::Unknown:
        break;
    }

    return false;
}

Result<void> Image::SetColor(ColorRef color) noexcept {
    if (!color.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!(color_ == color)) {
        color_ = color;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

Result<void> Image::TryAddChild(const SharedPtr<Element>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Vec2 Image::ComputeDesiredSize(float) const noexcept {
    Brush resolved;
    if (!ResolveBrush(resolved)) {
        return {};
    }

    return resolved.mode == BrushMode::None ? Vec2{} : resolved.imageSize;
}

Result<void> Image::OnPaint(PaintList& list, int32 layer) const noexcept {
    Brush resolved;
    if (!ResolveBrush(resolved)) {
        return Result<void>::Success();
    }

    // 렌더러가 죽은 brush의 id는 새 렌더러에서 다른 머티리얼일 수 있다 — material 없이 그린다
    // (41.12절 6항).
    if (materialBrush_ && !materialBrush_->IsRendererAlive()) {
        if (!deadBrushReported_) {
            deadBrushReported_ = true;
            Log::Warning(LogImage,
                         "Image material brush {Index}:{Generation} belongs to a destroyed "
                         "renderer; drawing without the material until a new brush is set",
                         materialBrush_->Id().index, materialBrush_->Id().generation);
        }

        resolved.material = NoUiMaterial;
    }

    return list.TryAddBrush(GetGeometry(), resolved,
                            color_.Resolve(list.Theme(), list.ColorContext()), layer);
}

AccessibleRole Image::GetAccessibleRole() const noexcept {
    return AccessibleRole::Image;
}

} // namespace rocks::ui
