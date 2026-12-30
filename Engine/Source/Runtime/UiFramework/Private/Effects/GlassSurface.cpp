#include <UiFramework/Effects/GlassSurface.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/PaintList.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Effects/GlassGroup.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiGlass{"UiFramework.Glass"};
// 그룹 공간에 대한 변환의 회전·기울임 성분을 0으로 볼 허용 오차다.
constexpr float GlassAxisTolerance = 1.0e-4f;

// 가장 가까운 조상 GlassGroup이다(없으면 nullptr). 조상 GlassSurface에서 멈춘다 — 유리 판 안의
// 유리는 바깥 그룹에 합치지 않고 판 위에 따로 그린다(43.10절 6).
const GlassGroup* FindGlassGroup(const Element& element) noexcept {
    for (const Element* parent = element.Parent(); parent != nullptr; parent = parent->Parent()) {
        if (const GlassGroup* group = ElementCast<GlassGroup>(parent)) {
            return group;
        }

        if (ElementCast<GlassSurface>(parent) != nullptr) {
            return nullptr;
        }
    }

    return nullptr;
}

} // namespace

Result<void> GlassSurface::Construct(Args&& args) noexcept {
    // 모양 출처는 하나다(43.8절 16).
    if (!args.shapeImage.IsNull() && !args.shapeAsset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto attached = SetCornerRadius(args.cornerRadius);
    if (attached && !args.shapeImage.IsNull()) {
        attached = SetShapeImage(args.shapeImage);
    }

    if (attached && !args.shapeAsset.IsNull()) {
        attached = SetShapeAsset(args.shapeAsset);
    }

    if (attached && args.style) {
        attached = SetStyle(args.style.Value());
    }

    if (attached) {
        attached = SetLowQualityFallbackBrush(args.fallback);
    }

    if (attached) {
        attached = args.content.AttachTo(*this);
    }

    SetLowQuality(args.lowQuality);
    return attached;
}

GlassSurface::GlassSurface(Allocator& allocator) noexcept : SizeBox(allocator) {
}

Result<void> GlassSurface::SetCornerRadius(Vec4 corners) noexcept {
    if (!corners.IsFinite() || corners.x < 0 || corners.y < 0 || corners.z < 0 || corners.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (cornerRadius_ != corners) {
        cornerRadius_ = corners;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

Vec4 GlassSurface::GetCornerRadius() const noexcept {
    return cornerRadius_;
}

Result<void> GlassSurface::SetShapeImage(VectorImageKey key) noexcept {
    if (key.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ClearShapeAsset();
    if (shapeImage_ != key) {
        shapeImage_ = key;
        shapeImageWarned_ = false;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

void GlassSurface::ClearShapeImage() noexcept {
    if (!shapeImage_.IsNull()) {
        shapeImage_ = {};
        InvalidatePaint();
    }
}

VectorImageKey GlassSurface::GetShapeImage() const noexcept {
    return shapeImage_;
}

Result<void> GlassSurface::SetShapeAsset(UiAssetKey key) noexcept {
    if (key.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ClearShapeImage();
    if (shapeAsset_ == key) {
        return Result<void>::Success();
    }

    shapeAsset_ = key;
    ResetShapeAssetWarnings();
    shapeLease_.Release();
    shapeState_ = {};
    SyncShapeLease(FindUiHostServices(), false);
    InvalidatePaint();
    // 다음 측정의 ApplyStyles가 다시 맞추고, 얻지 못했으면 그때 알린다.
    InvalidateStyles();
    return Result<void>::Success();
}

void GlassSurface::ClearShapeAsset() noexcept {
    if (shapeAsset_.IsNull()) {
        return;
    }

    shapeAsset_ = {};
    ResetShapeAssetWarnings();
    shapeLease_.Release();
    shapeState_ = {};
    InvalidatePaint();
}

UiAssetKey GlassSurface::GetShapeAsset() const noexcept {
    return shapeAsset_;
}

UiAssetState GlassSurface::GetShapeAssetState() const noexcept {
    if (!shapeLease_.IsHeld() || shapeLease_.Key() != shapeAsset_) {
        UiAssetState state;
        state.status = UiAssetStatus::Failed;
        state.error = ErrorCode::NotFound;
        return state;
    }

    return shapeLease_.Find();
}

void GlassSurface::SyncShapeLease(const UiHostServices* host, bool report) noexcept {
    if (shapeAsset_.IsNull() || host == nullptr) {
        return;
    }

    UiAssetResolver* resolver = host->AssetResolver();
    if (resolver == nullptr) {
        if (report && !noResolverWarned_) {
            noResolverWarned_ = true;
            Log::Warning(LogUiGlass,
                         "Glass shape asset {Key} has no asset resolver on its host; the glass is "
                         "not drawn until one is attached",
                         shapeAsset_.id);
        }

        return;
    }

    // 같은 해석기의 살아 있는 lease면 그대로 둔다(멱등 — 다시 붙거나 다시 측정해도).
    const bool current = shapeLease_.IsHeld() && shapeLease_.Key() == shapeAsset_ &&
                         shapeLease_.Resolver() == resolver && shapeLease_.IsResolverAlive();
    if (!current) {
        auto acquired = resolver->Acquire(shapeAsset_);
        if (!acquired) {
            shapeLease_.Release();
            if (report && !leaseWarned_) {
                leaseWarned_ = true;
                Log::Warning(LogUiGlass,
                             "Glass shape asset {Key} could not acquire a lease: {Error}",
                             shapeAsset_.id, acquired.Error());
            }

            return;
        }

        shapeLease_ = Move(acquired.Value());
    }

    // 읽기가 끝나거나 텍스처·메타가 바뀌면(해석기 revision이 다시 측정을 부른다) 다시 그린다.
    const UiAssetState state = shapeLease_.Find();
    if (state.status != shapeState_.status || state.kind != shapeState_.kind ||
        state.texture != shapeState_.texture || state.distanceField != shapeState_.distanceField) {
        shapeState_ = state;
        InvalidatePaint();
    }
}

bool GlassSurface::ResolveShapeTexture(GlassFieldTexture& out) const noexcept {
    const UiAssetState state = GetShapeAssetState();
    if (state.status != UiAssetStatus::Ready) {
        // 읽는 중은 Image처럼 그리지 않는다. 실패는 해석기가, 해석기 없음·lease 실패는
        // SyncShapeLease가 이미 알렸다.
        return false;
    }

    if (state.kind != UiAssetKind::Texture || !state.distanceField.IsDistanceField() ||
        state.texture == NoUiTexture) {
        if (!notFieldWarned_) {
            notFieldWarned_ = true;
            Log::Warning(LogUiGlass,
                         "Glass shape asset {Key} is not a distance field texture; the glass is "
                         "not drawn (enable distanceField on the Texture2D asset)",
                         shapeAsset_.id);
        }

        return false;
    }

    out.texture = state.texture;
    out.contentSize = state.distanceField.contentSize;
    out.spreadPixels = static_cast<float>(state.distanceField.spread);
    return true;
}

void GlassSurface::ResetShapeAssetWarnings() noexcept {
    noResolverWarned_ = false;
    leaseWarned_ = false;
    notFieldWarned_ = false;
}

Result<void> GlassSurface::AddGlass(PaintList& list, const GlassPaint& paint,
                                    int32 layer) const noexcept {
    auto added = list.TryAddGlass(GetGeometry(), paint, layer);
    if (added || shapeImage_.IsNull() || added.Error() == ErrorCode::OutOfMemory) {
        return added;
    }

    if (!shapeImageWarned_) {
        shapeImageWarned_ = true;
        Log::Warning(LogUiGlass,
                     "Glass shape image (key hash {Key}) could not be drawn ({Error}); this glass "
                     "surface is "
                     "not drawn",
                     shapeImage_.hash, added.Error());
    }

    return Result<void>::Success();
}

Result<void> GlassSurface::SetStyle(const GlassStyle& style) noexcept {
    if (!IsValidGlassStyle(style)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    styleExplicit_ = true;
    if (style_ != style) {
        style_ = style;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

void GlassSurface::UseThemeStyle() noexcept {
    if (styleExplicit_) {
        styleExplicit_ = false;
        // 다음 측정에서 활성 "Glass"를 다시 읽는다.
        InvalidateStyles();
    }
}

bool GlassSurface::IsThemeStyle() const noexcept {
    return !styleExplicit_;
}

const GlassStyle& GlassSurface::GetStyle() const noexcept {
    return style_;
}

void GlassSurface::SetLowQuality(bool enabled) noexcept {
    if (lowQuality_ != enabled) {
        lowQuality_ = enabled;
        InvalidatePaint();
    }
}

Result<void> GlassSurface::SetLowQualityFallbackBrush(const Brush& brush) noexcept {
    if (!brush.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (fallback_ != brush) {
        fallback_ = brush;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

void GlassSurface::ApplyStyles(const UiHostServices& host) noexcept {
    SizeBox::ApplyStyles(host);
    // 해석기를 늦게 달았거나 바꿨으면 여기서 다시 얻는다(41.16절 3 — Image와 같은 자리).
    SyncShapeLease(&host, true);
    if (styleExplicit_) {
        return;
    }

    // 활성 집합에 키가 없으면(등록부 없음 포함) 내장 기본값으로 돌린다.
    const GlassStyle* themed = host.FindStyle<GlassStyle>(GlassStyleName);
    const GlassStyle next = themed ? *themed : GlassStyle{};
    if (style_ != next) {
        style_ = next;
        InvalidatePaint();
    }
}

void GlassSurface::OnUiHostServicesChanged() noexcept {
    SizeBox::OnUiHostServicesChanged();
    SyncShapeLease(FindUiHostServices(), false);
    // 자리가 같아도 바깥 GlassGroup이 바뀌었을 수 있다. 그룹 값은 그릴 때 조상에서 읽으므로 다시
    // 그린다(CachePanel이 옛 그룹의 기록을 옮겨 쓰지 않게 — 53.10.2절).
    InvalidatePaint();
}

Result<void> GlassSurface::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (list.InheritedOpacity() <= 0) {
        return Result<void>::Success();
    }

    if (lowQuality_) {
        return list.TryAddBrush(GetGeometry(), fallback_, {1, 1, 1, 1}, layer);
    }

    // 텍스처 모양은 Ready 거리장일 때만 그린다(43.8절 16 — 해석 모양으로 대신 그리지 않는다).
    GlassFieldTexture fieldTexture;
    if (!shapeAsset_.IsNull() && !ResolveShapeTexture(fieldTexture)) {
        return Result<void>::Success();
    }

    // 거리장 모양은 반경을 쓰지 않는다(43.8절 4 — 기록은 0이어야 한다).
    const bool shaped = !shapeImage_.IsNull() || !shapeAsset_.IsNull();
    const Vec4 radius = shaped ? Vec4{} : cornerRadius_;
    GlassPaint paint;
    paint.shape.cornerRadius = radius;
    paint.shape.fieldImage = shapeImage_;
    paint.shape.fieldTexture = fieldTexture;
    paint.style = style_;
    const GlassGroup* group = FindGlassGroup(*this);
    if (group == nullptr) {
        return AddGlass(list, paint, layer);
    }

    // 그룹 공간에서 자기 사각형을 구한다: 자기 render = 그룹 render ∘ relative.
    const Geometry& space = group->GetGeometry();
    AffineTransform2D inverse;
    const bool invertible = space.render.TryInverse(inverse);
    const AffineTransform2D relative = inverse.Compose(GetGeometry().render);
    if (!invertible || math::Abs(relative.m01) > GlassAxisTolerance ||
        math::Abs(relative.m10) > GlassAxisTolerance || relative.m00 <= 0 || relative.m11 <= 0) {
        if (!rotatedMemberWarned_) {
            rotatedMemberWarned_ = true;
            Log::Warning(LogUiGlass,
                         "A glass surface is rotated or skewed relative to its glass group; it is "
                         "drawn alone and does not merge with the group");
        }

        return AddGlass(list, paint, layer);
    }

    const Vec2 size = GetGeometry().size;
    paint.style = group->GetStyle();
    paint.group = group->GroupKey();
    paint.space = space;
    paint.shape.rect = {{relative.tx, relative.ty},
                        {relative.tx + relative.m00 * size.x, relative.ty + relative.m11 * size.y}};
    paint.shape.cornerRadius = radius * math::Min(relative.m00, relative.m11);
    return AddGlass(list, paint, layer);
}

} // namespace rocks::ui
