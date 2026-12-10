#include <UiFramework/Effects/GlassSurface.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Effects/GlassGroup.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiGlass{"UiFramework.Glass"};
// 그룹 공간에 대한 변환의 회전·기울임 성분을 0으로 볼 허용 오차다.
constexpr float GlassAxisTolerance = 1.0e-4f;

// 가장 가까운 조상 GlassGroup이다(없으면 nullptr).
const GlassGroup* FindGlassGroup(const Element& element) noexcept {
    for (const Element* parent = element.Parent(); parent != nullptr; parent = parent->Parent()) {
        if (const GlassGroup* group = ElementCast<GlassGroup>(parent)) {
            return group;
        }
    }

    return nullptr;
}

} // namespace

Result<void> GlassSurface::Construct(Args&& args) noexcept {
    auto attached = SetCornerRadius(args.cornerRadius);
    if (attached && !args.shapeImage.IsNull()) {
        attached = SetShapeImage(args.shapeImage);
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

    if (shapeImage_ != key) {
        shapeImage_ = key;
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

Result<void> GlassSurface::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (list.InheritedOpacity() <= 0) {
        return Result<void>::Success();
    }

    if (lowQuality_) {
        return list.TryAddBrush(GetGeometry(), fallback_, {1, 1, 1, 1}, layer);
    }

    // 거리장 모양은 반경을 쓰지 않는다(43.8절 4 — 기록은 0이어야 한다).
    const bool shaped = !shapeImage_.IsNull();
    const Vec4 radius = shaped ? Vec4{} : cornerRadius_;
    GlassPaint paint;
    paint.shape.cornerRadius = radius;
    paint.shape.fieldImage = shapeImage_;
    paint.style = style_;
    const GlassGroup* group = FindGlassGroup(*this);
    if (group == nullptr) {
        return list.TryAddGlass(GetGeometry(), paint, layer);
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

        return list.TryAddGlass(GetGeometry(), paint, layer);
    }

    const Vec2 size = GetGeometry().size;
    paint.style = group->GetStyle();
    paint.group = group->GroupKey();
    paint.space = space;
    paint.shape.rect = {{relative.tx, relative.ty},
                        {relative.tx + relative.m00 * size.x, relative.ty + relative.m11 * size.y}};
    paint.shape.cornerRadius = radius * math::Min(relative.m00, relative.m11);
    return list.TryAddGlass(GetGeometry(), paint, layer);
}

} // namespace rocks::ui
