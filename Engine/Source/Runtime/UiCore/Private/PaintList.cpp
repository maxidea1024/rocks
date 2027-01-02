#include "LineBuilder.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Atomics.h>
#include <UiCore/Element.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

namespace {

// 9분할 브러시는 3×3 조각이고, 한 축은 경계 위치 넷으로 나뉜다.
constexpr usize NineSliceAxisCount = 3;
constexpr usize NineSlicePieceCount = NineSliceAxisCount * NineSliceAxisCount;
constexpr usize NineSliceEdgeCount = NineSliceAxisCount + 1;

// 글리프를 다시 래스터하는 배율의 단위(1/16)와 상한이다. 상한을 넘는 확대는 늘려 그린다(글리프
// 하나가 atlas를 넘지 않게).
constexpr float GlyphScaleSteps = 16;
constexpr float MaxGlyphRasterScale = 8;
// 두 축 배율을 같다고 보는 허용 오차(배율 대비)다.
constexpr float GlyphUniformScaleTolerance = 1e-3f;

// 뒤집지 않고 왼쪽이나 오른쪽으로 90도 돌린 변환이다(세로로 세운 글자 — 사이드바 탭).
bool IsQuarterTurn(const AffineTransform2D& render) noexcept {
    return render.m00 == 0 && render.m11 == 0 && render.m01 * render.m10 < 0;
}

// 글리프를 창 픽셀에 맞출 수 있는 변환이다: 회전·기울임이 없거나 90도 회전뿐이다.
bool IsGlyphSnapTransform(const AffineTransform2D& render) noexcept {
    return (render.m01 == 0 && render.m10 == 0 && render.m00 > 0 && render.m11 > 0) ||
           IsQuarterTurn(render);
}

// 지역 x·y 축의 배율이다(IsGlyphSnapTransform인 변환만).
Vec2 GlyphAxisScales(const AffineTransform2D& render) noexcept {
    return IsQuarterTurn(render) ? Vec2{math::Abs(render.m10), math::Abs(render.m01)}
                                 : Vec2{render.m00, render.m11};
}

// position을 옮겨 창 자리가 정수 픽셀이 되게 하는 지역 이동량이다(IsGlyphSnapTransform인 변환만).
Vec2 GlyphSnapOffset(Vec2 position, const AffineTransform2D& render) noexcept {
    const Vec2 window = render.Apply(position);
    const Vec2 delta{math::Round(window.x) - window.x, math::Round(window.y) - window.y};
    return IsQuarterTurn(render) ? Vec2{delta.y / render.m10, delta.x / render.m01}
                                 : Vec2{delta.x / render.m00, delta.y / render.m11};
}

// 그 배율로 래스터한 비트맵 글리프의 왼쪽 위다(지역 좌표). snap이면 펜 위치를 창 픽셀에 맞추고
// 정수 bearing을 더한다(UE와 같다). 아니면 펜에 bearing만 더한다 — 픽셀 맞춤을 끈 범위(Disabled)의
// 글자는 소수 위치에서 움직인다(UE는 글리프를 따로 반올림하지 않고 정점 Rounding만 쓴다 —
// Docs/Design/UiToolkit 52.2절 3).
Vec2 PlaceRasterGlyph(Vec2 pen, Vec2 bearing, const AffineTransform2D& render, bool snap) noexcept {
    const Vec2 placed = pen + bearing / GlyphAxisScales(render);
    return snap ? placed + GlyphSnapOffset(pen, render) : placed;
}

// 글리프를 다시 래스터할 배율이다. 0이면 배율 1 래스터를 그대로(배율이 1이 아니면 늘려) 그린다.
// 두 축 배율이 같을 때만 쓰고, 애니메이션 확대가 cache를 끝없이 늘리지 않게 1/16 단위로 맞춘다.
// 채움 run과 외곽선 run이 함께 쓴다(규칙이 다르면 외곽선 고리가 채움과 어긋난다 — 45.2절 6항).
float GlyphRasterScale(const AffineTransform2D& render) noexcept {
    const Vec2 scales = GlyphAxisScales(render);
    if (!IsGlyphSnapTransform(render) ||
        math::Abs(scales.x - scales.y) > scales.x * GlyphUniformScaleTolerance) {
        return 0;
    }

    const float quantized = math::Round(scales.x * GlyphScaleSteps) / GlyphScaleSteps;
    return quantized > 0 && quantized != 1 && quantized <= MaxGlyphRasterScale ? quantized : 0;
}

// 목록의 맞춤 값과 관계없이 꼭짓점을 맞추지 않는 기록이다(Docs/Design/UiToolkit 52.2절 3 — UE처럼
// 요소 단위라 바깥 SnapToPixel 범위가 다시 켜지 못한다, DrawElementTypes.cpp 178–182행).
//   - 거리장 글리프: 반올림이 위치만 나쁘게 한다(UE ElementBatcher 3806–3810행).
//   - 삼각형: 정점이 이미 최종 좌표다(UE custom verts).
//   - 흐림·유리·배경 복사: 정점 색 칸의 지역 상자와 AA 여유가 덮음을 정한다(UE에 없는 요소).
//   - AA 선·대시 선: UE MakeLines(AA — 648–653행)·MakeDashedLines(676·735행)는 NoPixelSnapping이다.
//     점별 색 AA 선도 맞추지 않는다(UE는 712–714행에서 맞춤 — 47.6절 목록의 의도한 차이).
bool NeverSnapsVertices(const PaintBox& box) noexcept {
    const bool smoothLine = box.kind == PaintBoxKind::Lines &&
                            (box.lineAntialias || box.dashLength >= LineMinDashLength);
    return box.distanceField.mode != PaintDistanceFieldMode::None ||
           box.kind == PaintBoxKind::Mesh || box.operation != PaintOperation::Draw || smoothLine;
}

// 그릴 수 있는 거리장 값이다(None은 나머지 칸을 보지 않는다 — 49.2절 UO1a).
bool IsDrawableDistanceField(const PaintDistanceField& field) noexcept {
    switch (field.mode) {
    case PaintDistanceFieldMode::None:
        return true;
    case PaintDistanceFieldMode::Sdf:
    case PaintDistanceFieldMode::Msdf:
        break;
    default:
        return false;
    }

    if (field.mode == PaintDistanceFieldMode::Msdf && !field.multichannel) {
        return false;
    }

    // bias가 0 이하면 거리장 끝 0 texel까지 칠해져 글리프 사각형이 드러난다(바깥 spread가
    // 외곽선보다 좁음 — UE는 외곽선 두께로 spread를 넓혀 이 값이 나오지 않는다).
    return math::IsFinite(field.pixelSpread) && field.pixelSpread > 0 &&
           math::IsFinite(field.emSpread) && field.emSpread > 0 && field.bias > 0 &&
           field.bias < 1 && math::IsFinite(field.emSize) && field.emSize > 0;
}

// 외곽선 em을 bias에 반영한 거리장 외곽선 값이다(UE ElementBatcher 3441–3461·3530–3532행). MTSDF는
// 외곽선 모서리가 mitered가 아니면 실제 거리 채널(Sdf)을 쓴다.
PaintDistanceField OutlinedDistanceField(const PaintDistanceField& fill, float emOutline,
                                         const PaintGlyphOutline& outline) noexcept {
    PaintDistanceField field = fill;
    field.bias = fill.bias - emOutline / fill.emSpread;
    if (fill.multichannel && !outline.mitered) {
        field.mode = PaintDistanceFieldMode::Sdf;
    }

    return field;
}

// resolver 없는 거리장 글리프의 외곽선 값이다. UE는 외곽선 두께를 화소로 반올림하므로 축 정렬
// 등배율 변환이면 그 배율의 화소로 반올림한다(49.2절 UO1a).
PaintDistanceField DistanceFieldOutline(const PaintDistanceField& fill,
                                        const AffineTransform2D& render,
                                        const PaintGlyphOutline& outline) noexcept {
    const Vec2 scales = GlyphAxisScales(render);
    const bool uniform = IsGlyphSnapTransform(render) &&
                         math::Abs(scales.x - scales.y) <= scales.x * GlyphUniformScaleTolerance;
    const float emOutline = uniform
                                ? math::Round(outline.size * scales.x) / (fill.emSize * scales.x)
                                : outline.size / fill.emSize;
    return OutlinedDistanceField(fill, emOutline, outline);
}

// resolver가 scale 배율·외곽선으로 만든 거리장 글리프의 외곽선 값이다. 같은 배율로 반올림하므로
// UE RoundToFloat(OutlineSize × FontScale) ÷ TargetPpem과 같다(emSize × scale = 목표 ppem —
// 49.2절 UO1b2).
PaintDistanceField DistanceFieldOutlineAtScale(const PaintDistanceField& fill, float scale,
                                               const PaintGlyphOutline& outline) noexcept {
    return OutlinedDistanceField(fill, math::Round(outline.size * scale) / (fill.emSize * scale),
                                 outline);
}

// 거리장 글리프 상자의 배치 변환이다. skew가 있으면 기준선(펜 위치 y)을 축으로 shear한다(UE
// ElementBatcher 3793–3801행 — x += skew × 기준선 위 높이, Docs/Design/UiToolkit 49.2절 UO1b3).
// 거리장은 기울이지 않고 만들므로 정점이 기울인다.
AffineTransform2D DistanceFieldGlyphPlacement(Vec2 position, float baseline, float skew) noexcept {
    return {1, -skew, 0, 1, position.x + skew * (baseline - position.y), position.y};
}

constexpr LogCategory LogUiPaintList{"UiCore.PaintList"};

// 거리장 계약 위반 누계다(프로세스 전체). 같은 글자를 프레임마다 다시 기록하므로 첫 위반만 Error로
// 남기고, 기록 거절(InvalidArgument)은 매번 한다.
platform::Atomic<uint64> distanceFieldRejections{0};

bool IsFirstDistanceFieldRejection() noexcept {
    return distanceFieldRejections.FetchAdd<platform::MemoryOrder::Relaxed>(1) == 0;
}

// resolver가 그릴 수 없는 거리장 값을 돌려줬다(계약 위반 — 원인을 남기고 기록을 거절한다).
Result<void> RejectResolvedDistanceField(float outlineSize) noexcept {
    if (IsFirstDistanceFieldRejection()) {
        Log::Error(LogUiPaintList,
                   "A glyph resolver returned a distance field that cannot be drawn (outline "
                   "{Size} units); check its spread, bias and em size (further distance field "
                   "rejections are not logged)",
                   outlineSize);
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 외곽선이 거리장 바깥 spread보다 두껍다(계약 위반 — 외곽선이 든 키로 만든 거리장이어야 한다).
Result<void> RejectThickDistanceFieldOutline(float outlineSize) noexcept {
    if (IsFirstDistanceFieldRejection()) {
        Log::Error(LogUiPaintList,
                   "A distance field glyph outline of {Size} units is wider than the field's "
                   "outer spread; the glyph must come from a field made with that outline "
                   "(further distance field rejections are not logged)",
                   outlineSize);
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 외곽선 글리프 resolve 실패 누계다(프로세스 전체 — 여러 창이 다른 스레드에서 기록한다).
platform::Atomic<uint64> glyphOutlineFailures{0};

// 실패를 세고 프로세스 첫 실패만 남긴다(atlas가 계속 차면 프레임마다 쌓이지 않게 — 45.2절 6항).
void ReportGlyphOutlineFailure(ErrorCode error) noexcept {
    if (glyphOutlineFailures.FetchAdd<platform::MemoryOrder::Relaxed>(1) == 0) {
        Log::Warning(LogUiPaintList,
                     "A text outline glyph could not be rasterized and is skipped: {Error} "
                     "(further outline glyph failures are counted but not logged)",
                     ErrorCodeName(error));
    }
}

// 비운 글리프 텍스처를 다시 찾지 못한 누계다(외곽선과 같은 규칙).
platform::Atomic<uint64> glyphResolveFailures{0};

void ReportGlyphResolveFailure(ErrorCode error) noexcept {
    if (glyphResolveFailures.FetchAdd<platform::MemoryOrder::Relaxed>(1) == 0) {
        Log::Warning(LogUiPaintList,
                     "A text glyph could not be rasterized again after the glyph cache was "
                     "flushed and is skipped: {Error} (further failures are counted but not "
                     "logged)",
                     ErrorCodeName(error));
    }
}

} // namespace

PaintList::PaintList(Allocator& allocator) noexcept
    : boxes_(allocator), clips_(allocator), zones_(allocator), points_(allocator),
      glass_(allocator), deferred_(allocator), deferredPopups_(allocator) {
}

namespace {

// space x transform이다. 2x2 성분마다 같은 행·열의 가장 큰 성분 대비 SpaceAxisTolerance 이하이면
// 0으로 맞춘다(회전한 요소의 역을 곱해 상쇄한 회전이 실수 오차로 남으면 clip·글리프 맞춤이 축
// 정렬로 보지 못한다). 행·열 기준이라 아주 납작한 배율(펼침 애니메이션 시작)의 작은 대각 성분은
// 0이 되지 않는다.
AffineTransform2D ApplySpace(const AffineTransform2D& space,
                             const AffineTransform2D& transform) noexcept {
    const AffineTransform2D composed = space.Compose(transform);
    const float m00 = math::Abs(composed.m00);
    const float m01 = math::Abs(composed.m01);
    const float m10 = math::Abs(composed.m10);
    const float m11 = math::Abs(composed.m11);
    const auto clean = [](float value, float reference) noexcept {
        return math::Abs(value) <= reference * SpaceAxisTolerance ? 0.0f : value;
    };
    AffineTransform2D result = composed;
    result.m00 = clean(composed.m00, math::Max(math::Max(m00, m01), m10));
    result.m01 = clean(composed.m01, math::Max(math::Max(m00, m01), m11));
    result.m10 = clean(composed.m10, math::Max(math::Max(m10, m11), m00));
    result.m11 = clean(composed.m11, math::Max(math::Max(m10, m11), m01));
    return result;
}

// transform으로 옮긴 사각형 (0, 0)–size의 네 꼭짓점이다.
ClipZone TransformedZone(const AffineTransform2D& transform, Vec2 size) noexcept {
    return {transform.Apply({0, 0}), transform.Apply({size.x, 0}), transform.Apply({0, size.y}),
            transform.Apply(size)};
}

// 축 정렬 사각형의 zone이다.
ClipZone RectZone(const Box2<float>& rect) noexcept {
    return {rect.min, {rect.max.x, rect.min.y}, {rect.min.x, rect.max.y}, rect.max};
}

bool IsFiniteZone(const ClipZone& zone) noexcept {
    return zone.topLeft.IsFinite() && zone.topRight.IsFinite() && zone.bottomLeft.IsFinite() &&
           zone.bottomRight.IsFinite();
}

// 두 변이 축에 평행한지다(UE FSlateClippingZone::InitializeFromArbitraryPoints — 왼쪽 변과 아래
// 변, 또는 그 90도 회전 쌍을 ClipAxisTolerancePixels로 본다).
bool IsAxisAlignedZone(const ClipZone& zone) noexcept {
    const auto near = [](float left, float right) noexcept {
        return math::Abs(left - right) <= ClipAxisTolerancePixels;
    };
    if (near(zone.topLeft.x, zone.bottomLeft.x)) {
        return near(zone.bottomLeft.y, zone.bottomRight.y);
    }

    if (near(zone.topLeft.y, zone.bottomLeft.y)) {
        return near(zone.bottomLeft.x, zone.bottomRight.x);
    }

    return false;
}

// 축 정렬 zone의 사각형이다(UE처럼 왼쪽 위·오른쪽 아래 꼭짓점으로 정한다).
Box2<float> AlignedZoneRect(const ClipZone& zone) noexcept {
    return {ComponentMin(zone.topLeft, zone.bottomRight),
            ComponentMax(zone.topLeft, zone.bottomRight)};
}

// 경계 두 개의 교집합이다(비면 min > max).
Box2<float> IntersectBounds(const Box2<float>& left, const Box2<float>& right) noexcept {
    return {ComponentMax(left.min, right.min), ComponentMin(left.max, right.max)};
}

bool IsEmptyBounds(const Box2<float>& bounds) noexcept {
    return bounds.min.x >= bounds.max.x || bounds.min.y >= bounds.max.y;
}

} // namespace

void PaintList::SetRecordSpace(const AffineTransform2D& space) noexcept {
    recordSpace_ = space;
}

const AffineTransform2D& PaintList::RecordSpace() const noexcept {
    return recordSpace_;
}

const Geometry& PaintList::Spaced(const Geometry& geometry, Geometry& spaced) const noexcept {
    if (recordSpace_ == AffineTransform2D{}) {
        return geometry;
    }

    spaced.size = geometry.size;
    spaced.layout = ApplySpace(recordSpace_, geometry.layout);
    spaced.render = ApplySpace(recordSpace_, geometry.render);
    return spaced;
}

AffineTransform2D PaintList::SpacedTransform(const AffineTransform2D& transform) const noexcept {
    return recordSpace_ == AffineTransform2D{} ? transform : ApplySpace(recordSpace_, transform);
}

Result<void> PaintList::TryAddBox(const PaintBox& box) noexcept {
    if (recordSpace_ == AffineTransform2D{}) {
        return RecordBox(box);
    }

    PaintBox spaced = box;
    (void)Spaced(box.geometry, spaced.geometry);
    if (box.hasClip && !box.emptyClip) {
        // 직접 준 clip(창 좌표 사각형)도 공간으로 옮긴다. 공간이 축 정렬이 아니면 옮긴 사각형은
        // zone이다(45.7절 SH-F4 1항 — PushClip과 같은 판정).
        const AffineTransform2D space = SpacedTransform({});
        const Vec2 origin = space.Apply(box.clip.min);
        const ClipZone zone = TransformedZone(
            {space.m00, space.m01, space.m10, space.m11, origin.x, origin.y}, box.clip.Size());
        if (!IsFiniteZone(zone)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!IsAxisAlignedZone(zone)) {
            // 넓이 0인 직접 clip은 빈 clip이다(RecordClip과 같다).
            const Vec2 clipSize = box.clip.Size();
            if (clipSize.x == 0 || clipSize.y == 0) {
                spaced.emptyClip = true;
                return RecordBox(spaced);
            }

            return RecordBox(spaced, &zone);
        }

        spaced.clip = AlignedZoneRect(zone);
    }

    return RecordBox(spaced);
}

Result<void> PaintList::TryAddGlyphRun(const Geometry& geometry, Span<const PaintGlyph> glyphs,
                                       LinearColor color, int32 layer,
                                       bool useGlyphColor) noexcept {
    // 중간 글리프에서 실패하면(resolver 계약 위반 등) 앞서 기록한 글리프도 되돌린다(run 전체가
    // 기록되거나 하나도 기록되지 않는다).
    const RecordMark mark = Mark();
    Geometry spaced;
    auto recorded = RecordGlyphRun(Spaced(geometry, spaced), glyphs, color, layer, useGlyphColor);
    if (!recorded) {
        Rewind(mark);
    }

    return recorded;
}

Result<void> PaintList::TryAddGlyphOutlineRun(const Geometry& geometry,
                                              Span<const PaintGlyph> glyphs,
                                              const PaintGlyphOutline& outline, LinearColor color,
                                              int32 layer, GlyphOutlineMissing missing) noexcept {
    const RecordMark mark = Mark();
    Geometry spaced;
    auto recorded =
        RecordGlyphOutlineRun(Spaced(geometry, spaced), glyphs, outline, color, layer, missing);
    if (!recorded) {
        Rewind(mark);
    }

    return recorded;
}

Result<void> PaintList::TryAddBrushRegion(const Geometry& geometry, const Brush& brush,
                                          LinearColor color, int32 layer,
                                          Box2<float> localRegion) noexcept {
    Geometry spaced;
    return RecordBrushRegion(Spaced(geometry, spaced), brush, color, layer, localRegion);
}

Result<void> PaintList::TryAddBrush(const Geometry& geometry, const Brush& brush, LinearColor color,
                                    int32 layer) noexcept {
    Geometry spaced;
    return RecordBrush(Spaced(geometry, spaced), brush, color, layer);
}

Result<void> PaintList::TryAddBoxShadow(const Geometry& geometry, Vec4 radii,
                                        const PaintBoxShadow& shadow, int32 layer) noexcept {
    Geometry spaced;
    return RecordBoxShadow(Spaced(geometry, spaced), radii, shadow, layer);
}

Result<void> PaintList::TryAddGradient(const Geometry& geometry, Span<const GradientStop> stops,
                                       GradientAxis axis, Vec4 cornerRadius, int32 layer) noexcept {
    Geometry spaced;
    return RecordGradient(Spaced(geometry, spaced), stops, axis, cornerRadius, layer);
}

Result<void> PaintList::TryAddLines(const Geometry& geometry, Span<const Vec2> points,
                                    const LineStyle& style, int32 layer) noexcept {
    Geometry spaced;
    return RecordLines(Spaced(geometry, spaced), points, style, layer);
}

Result<void> PaintList::TryAddTriangles(const Geometry& geometry, Span<const Vec2> vertices,
                                        LinearColor color, int32 layer) noexcept {
    Geometry spaced;
    return RecordTriangles(Spaced(geometry, spaced), vertices, color, layer);
}

Result<void> PaintList::TryAddMesh(const Geometry& geometry, Span<const PaintPoint> points,
                                   const PaintMesh& mesh, int32 layer) noexcept {
    Geometry spaced;
    return RecordMesh(Spaced(geometry, spaced), points, mesh, layer);
}

Result<void> PaintList::TryAddGlass(const Geometry& geometry, const GlassPaint& paint,
                                    int32 layer) noexcept {
    Geometry spaced;
    const Geometry& recorded = Spaced(geometry, spaced);
    if (paint.group == NoGlassGroup || recordSpace_ == AffineTransform2D{}) {
        return RecordGlass(recorded, paint, layer);
    }

    // 그룹 멤버는 그룹 공간(창 좌표 geometry)도 기록 공간으로 옮긴다(43.7절 2).
    GlassPaint member = paint;
    (void)Spaced(paint.space, member.space);
    return RecordGlass(recorded, member, layer);
}

Result<void> PaintList::PushClip(const Geometry& geometry) noexcept {
    return PushClip(geometry, ClipOptions{});
}

Result<void> PaintList::PushClip(const Geometry& geometry, ClipOptions options) noexcept {
    Geometry spaced;
    return RecordClip(Spaced(geometry, spaced), options);
}

Result<void> PaintList::RecordBox(const PaintBox& box, const ClipZone* directZone) noexcept {
    // 거리장 상자는 텍스처를 읽는 보통 사각형이어야 한다(둥근 상자·선·머티리얼이 그리기 종류
    // 우선순위에서 거리장을 조용히 이기지 않게 — 49.2절 UO1a 리뷰 반영).
    if (box.distanceField.mode != PaintDistanceFieldMode::None &&
        (!IsDrawableDistanceField(box.distanceField) || box.resource.IsNull() ||
         box.kind != PaintBoxKind::Box || box.roundedBox || !box.material.IsNull() ||
         box.operation != PaintOperation::Draw)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (box.blend != PaintBlend::Translucent &&
        (static_cast<uint32>(box.blend) >= PaintBlendCount || !box.material.IsNull() ||
         box.kind == PaintBoxKind::Lines || box.roundedBox ||
         box.distanceField.mode != PaintDistanceFieldMode::None ||
         box.operation != PaintOperation::Draw)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PaintBox clipped = box;
    clipped.clipZoneFirst = 0;
    clipped.clipZoneCount = 0;
    clipped.pixelSnap = pixelSnap_ && !NeverSnapsVertices(box);
    if (box.operation == PaintOperation::Draw) {
        const float opacity =
            disabled_ && !disabledExempt_ ? opacity_ * DisabledEffectOpacity : opacity_;
        clipped.color.a *= opacity;
        clipped.outlineColor.a *= opacity;
        clipped.endColor.a *= opacity;
    }

    // 실패하면 이번에 더한 zone을 되돌린다(목록을 그대로 둔다).
    const usize zoneMark = zones_.Size();
    const bool hasCurrent = !clips_.IsEmpty();
    const ClipState current = hasCurrent ? clips_[clips_.Size() - 1] : ClipState{};
    // 바깥 범위는 지금 clip 상태 값이다(48.2.3절).
    clipped.outerBarrierOnly = current.outerBarrierOnly;
    if (directZone) {
        // 축 정렬이 아닌 직접 clip은 지금 clip 상태 아래에 zone 하나를 더한 상태다(45.7절 SH-F4
        // 1항).
        auto made = MakeZoneState(hasCurrent ? &current : nullptr, *directZone);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const ClipState& state = made.Value();
        clipped.hasClip = true;
        clipped.emptyClip = state.empty;
        clipped.clip = state.bounds;
        clipped.clipZoneFirst = state.zoneFirst;
        clipped.clipZoneCount = state.zoneCount;
    } else if (hasCurrent) {
        // 사각형 직접 clip은 지금 clip과 교차한다(zone 목록은 그대로 — scissor가 사각형을 맡는다).
        clipped.clip = box.hasClip ? IntersectBounds(box.clip, current.bounds) : current.bounds;
        clipped.emptyClip =
            (box.hasClip && box.emptyClip) || current.empty || IsEmptyBounds(clipped.clip);
        clipped.hasClip = true;
        clipped.clipZoneFirst = current.zoneFirst;
        clipped.clipZoneCount = current.zoneCount;
    }

    auto pushed = boxes_.TryPushBack(clipped);
    if (!pushed) {
        (void)zones_.TryResize(zoneMark);
    }

    return pushed;
}

Result<void> PaintList::RecordGlyphRun(const Geometry& geometry, Span<const PaintGlyph> glyphs,
                                       LinearColor color, int32 layer,
                                       bool useGlyphColor) noexcept {
    if (!color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto tint = [color, useGlyphColor](LinearColor glyph) noexcept {
        return useGlyphColor ? color * glyph
                             : LinearColor(color.r, color.g, color.b, color.a * glyph.a);
    };
    usize count = 0;
    for (const PaintGlyph& glyph : glyphs) {
        if (!glyph.position.IsFinite() || !glyph.size.IsFinite() || glyph.size.x < 0 ||
            glyph.size.y < 0 || !glyph.uv.IsValid() || !tint(glyph.tint).IsFinite() ||
            !IsDrawableDistanceField(glyph.distanceField) || !glyph.source.penOffset.IsFinite() ||
            !math::IsFinite(glyph.source.skew)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (glyph.size.x > 0 && glyph.size.y > 0) {
            if (glyph.resource.IsNull()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            ++count;
        }
    }

    if (count > MaxSize - boxes_.Size()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    auto reserved = boxes_.TryEnsureCapacity(boxes_.Size() + count);
    if (!reserved) {
        return reserved;
    }

    // 회전·기울임이 없거나 90도로 돌린 변환이면 글리프 왼쪽 위를 창 픽셀에 맞춘다(UE 글자 픽셀
    // 맞춤). 가운데 정렬 등으로 0.5 px에 놓인 글리프는 두 픽셀에 걸쳐 보간되어 뿌옇게 보인다. 픽셀
    // 맞춤을 끈 범위(PixelSnapping::Disabled)에서는 맞추지 않는다(52.2절 3).
    const AffineTransform2D& render = geometry.render;
    const bool snap = pixelSnap_ && IsGlyphSnapTransform(render);
    const float rasterScale = GlyphRasterScale(render);
    for (const PaintGlyph& glyph : glyphs) {
        if (glyph.size.x == 0 || glyph.size.y == 0) {
            continue;
        }

        Vec2 position = glyph.position;
        Vec2 size = glyph.size;
        SlotHandle resource = glyph.resource;
        Box2<float> uv = glyph.uv;
        PaintDistanceField field = glyph.distanceField;
        // 거리장 글리프는 화소에 맞추지 않는다(UE는 거리장 정점을 반올림하지 않는다 —
        // ElementBatcher 3793–3806행, 49.2절 UO1a). 그리는 배율이 1이 아니면 resolver가 그 배율의
        // 거리장을 준다(UE는 FontScale로 spread를 정한다 — 49.2절 UO1b2).
        bool placed = field.mode != PaintDistanceFieldMode::None;
        // 글리프를 받은 뒤 글꼴 cache를 비웠으면 resource는 놓은 텍스처다. 배율과 상관없이 다시
        // 찾고, 찾지 못하면 그리지 않는다(Docs/Design/Font 13.3절).
        const bool stale =
            glyph.source.resolver != nullptr &&
            glyph.source.resolver->ResourceRevision() != glyph.source.resourceRevision;
        if (glyph.source.resolver != nullptr && (rasterScale > 0 || stale)) {
            const float resolveScale = rasterScale > 0 ? rasterScale : 1.0f;
            auto resolved = glyph.source.resolver->Resolve(glyph.source, resolveScale, {});
            if (!resolved && stale) {
                ReportGlyphResolveFailure(resolved.Error());
                continue;
            }

            if (resolved) {
                const ResolvedGlyph& raster = resolved.Value();
                if (raster.size.x <= 0 || raster.size.y <= 0) {
                    continue;
                }

                const Vec2 pen = position + glyph.source.penOffset;
                if (raster.distanceField.mode != PaintDistanceFieldMode::None) {
                    if (!IsDrawableDistanceField(raster.distanceField)) {
                        return RejectResolvedDistanceField(0);
                    }

                    position = pen + raster.offset / resolveScale;
                    size = raster.size / resolveScale;
                    placed = true;
                } else if (rasterScale > 0) {
                    position = PlaceRasterGlyph(pen, raster.offset, render, snap);
                    size = raster.size / GlyphAxisScales(render);
                    placed = true;
                } else {
                    // 배율 1 글리프다. 셰이핑이 놓은 글리프와 같은 자리에 같은 맞춤으로 둔다.
                    position = pen + raster.offset;
                    size = raster.size;
                    placed = false;
                }

                resource = raster.resource;
                uv = raster.uv;
                field = raster.distanceField;
            }
        }

        if (!placed && snap) {
            position += GlyphSnapOffset(position, render);
        }

        // 거리장 글리프는 기울임을 정점 shear로 넣는다. 비트맵은 skew로 래스터되어 왔으므로
        // 그대로 놓는다(두 번 기울지 않게 — 49.2절 UO1b3).
        const AffineTransform2D offset =
            field.mode != PaintDistanceFieldMode::None
                ? DistanceFieldGlyphPlacement(position, (glyph.position + glyph.source.penOffset).y,
                                              glyph.source.skew)
                : AffineTransform2D{1, 0, 0, 1, position.x, position.y};
        PaintBox box{geometry.MakeChild(size, offset, {}, {}), tint(glyph.tint), layer};
        box.resource = resource;
        box.uvStart = uv.min;
        box.uvEnd = uv.max;
        box.distanceField = field;
        auto added = RecordBox(box);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PaintList::RecordGlyphOutlineRun(const Geometry& geometry,
                                              Span<const PaintGlyph> glyphs,
                                              const PaintGlyphOutline& outline, LinearColor color,
                                              int32 layer, GlyphOutlineMissing missing) noexcept {
    if (!color.IsFinite() || !(outline.size >= 0) || !math::IsFinite(outline.size) ||
        (missing != GlyphOutlineMissing::Skip && missing != GlyphOutlineMissing::Fill)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool fillMissing = missing == GlyphOutlineMissing::Fill;
    usize count = 0;
    for (const PaintGlyph& glyph : glyphs) {
        if (!glyph.position.IsFinite() || !glyph.size.IsFinite() || glyph.size.x < 0 ||
            glyph.size.y < 0 || !glyph.source.penOffset.IsFinite() ||
            !math::IsFinite(glyph.source.skew) || !IsDrawableDistanceField(glyph.distanceField)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 공백(채움 화소 없음)은 외곽선도 없다. 거리장 글리프는 같은 거리장으로 외곽선을 그린다.
        const bool distanceField = glyph.distanceField.mode != PaintDistanceFieldMode::None;
        if (distanceField && glyph.size.x > 0 && glyph.size.y > 0 &&
            (glyph.resource.IsNull() || !glyph.uv.IsValid())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 외곽선이 거리장 바깥 spread보다 두꺼우면 그릴 수 없다(계약 위반 — 외곽선이 든 키로
        // 만든 거리장이어야 한다, 49.2절 UO1a 리뷰 반영). resolver가 있으면 외곽선이 든 거리장을
        // 받으므로 그 값을 받은 뒤 본다. 그리지 않는 외곽선(투명)은 보지 않는다.
        if (distanceField && glyph.source.resolver == nullptr && glyph.size.x > 0 &&
            glyph.size.y > 0 && outline.size > 0 && color.a != 0 &&
            !IsDrawableDistanceField(
                DistanceFieldOutline(glyph.distanceField, geometry.render, outline))) {
            return RejectThickDistanceFieldOutline(outline.size);
        }

        if (glyph.size.x > 0 && glyph.size.y > 0 &&
            (distanceField || glyph.source.resolver != nullptr || fillMissing)) {
            ++count;
        }
    }

    if (outline.size == 0 || color.a == 0 || count == 0) {
        return Result<void>::Success();
    }

    if (count > MaxSize - boxes_.Size()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    auto reserved = boxes_.TryEnsureCapacity(boxes_.Size() + count);
    if (!reserved) {
        return reserved;
    }

    // 채움 run과 같은 배율 규칙이다. 다시 래스터하지 않는 경우(배율 1 포함)도 외곽선 글리프는
    // 셰이핑 때 만들어 두지 않으므로 배율 1로 resolve해 채움처럼 놓는다.
    const AffineTransform2D& render = geometry.render;
    const bool snap = pixelSnap_ && IsGlyphSnapTransform(render);
    const float rasterScale = GlyphRasterScale(render);

    // 외곽선 글리프가 없는 글리프를 채움 실루엣으로 그린다.
    const auto fillInstead = [&](const PaintGlyph& glyph) noexcept -> Result<void> {
        if (!fillMissing) {
            return Result<void>::Success();
        }

        return RecordGlyphRun(geometry, {&glyph, 1}, color, layer, false);
    };
    for (const PaintGlyph& glyph : glyphs) {
        if (glyph.size.x == 0 || glyph.size.y == 0) {
            continue;
        }

        if (glyph.distanceField.mode != PaintDistanceFieldMode::None &&
            glyph.source.resolver == nullptr) {
            // 외곽선은 따로 래스터하지 않고 같은 사각형에 낮춘 bias로 그린다(UE EmOutlineSize).
            // 채움과 같은 shear다.
            const AffineTransform2D offset = DistanceFieldGlyphPlacement(
                glyph.position, (glyph.position + glyph.source.penOffset).y, glyph.source.skew);
            PaintBox box{geometry.MakeChild(glyph.size, offset, {}, {}), color, layer};
            box.resource = glyph.resource;
            box.uvStart = glyph.uv.min;
            box.uvEnd = glyph.uv.max;
            box.distanceField = DistanceFieldOutline(glyph.distanceField, render, outline);
            auto added = RecordBox(box);
            if (!added) {
                return added;
            }

            continue;
        }

        if (glyph.source.resolver == nullptr) {
            auto filled = fillInstead(glyph);
            if (!filled) {
                return filled;
            }

            continue;
        }

        const float resolveScale = rasterScale > 0 ? rasterScale : 1.0f;
        auto resolved = glyph.source.resolver->Resolve(glyph.source, resolveScale, outline);
        if (!resolved) {
            // 실패는 세고, 외곽선 그림자(Fill)는 실루엣으로라도 그려 그림자가 빠지지 않게 한다.
            ReportGlyphOutlineFailure(resolved.Error());
            auto filled = fillInstead(glyph);
            if (!filled) {
                return filled;
            }

            continue;
        }

        const ResolvedGlyph& raster = resolved.Value();
        if (raster.size.x <= 0 || raster.size.y <= 0) {
            auto filled = fillInstead(glyph);
            if (!filled) {
                return filled;
            }

            continue;
        }

        // 펜 위치를 기준으로 놓는다(외곽선 bearing이 외곽선만큼 바깥이라 채움과 맞는다).
        const Vec2 pen = glyph.position + glyph.source.penOffset;
        if (raster.distanceField.mode != PaintDistanceFieldMode::None) {
            // 외곽선이 든 키의 거리장이다(바깥 spread에 외곽선이 든다 — UE FontCache 1349행).
            // 반올림하지 않고 놓고, bias를 같은 배율로 반올림한 외곽선 em만큼 낮춘다.
            const PaintDistanceField ring =
                DistanceFieldOutlineAtScale(raster.distanceField, resolveScale, outline);
            if (!IsDrawableDistanceField(raster.distanceField) || !IsDrawableDistanceField(ring)) {
                return RejectResolvedDistanceField(outline.size);
            }

            const Vec2 position = pen + raster.offset / resolveScale;
            const AffineTransform2D offset =
                DistanceFieldGlyphPlacement(position, pen.y, glyph.source.skew);
            PaintBox box{geometry.MakeChild(raster.size / resolveScale, offset, {}, {}), color,
                         layer};
            box.resource = raster.resource;
            box.uvStart = raster.uv.min;
            box.uvEnd = raster.uv.max;
            box.distanceField = ring;
            auto added = RecordBox(box);
            if (!added) {
                return added;
            }

            continue;
        }

        Vec2 position;
        Vec2 size;
        if (rasterScale > 0) {
            position = PlaceRasterGlyph(pen, raster.offset, render, snap);
            size = raster.size / GlyphAxisScales(render);
        } else {
            position = pen + raster.offset;
            size = raster.size;
            if (snap) {
                position += GlyphSnapOffset(position, render);
            }
        }

        const AffineTransform2D offset{1, 0, 0, 1, position.x, position.y};
        PaintBox box{geometry.MakeChild(size, offset, {}, {}), color, layer};
        box.resource = raster.resource;
        box.uvStart = raster.uv.min;
        box.uvEnd = raster.uv.max;
        auto added = RecordBox(box);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

uint64 PaintList::GlyphResolveFailures() noexcept {
    return glyphResolveFailures.Load<platform::MemoryOrder::Relaxed>();
}

uint64 PaintList::GlyphOutlineFailures() noexcept {
    return glyphOutlineFailures.Load<platform::MemoryOrder::Relaxed>();
}

namespace {

struct SliceAxis {
    float positions[NineSliceEdgeCount];
    float uvs[NineSliceEdgeCount];
};

SliceAxis Slice(float length, float original, float before, float after, float uvMin, float uvMax,
                bool mirror) noexcept {
    const float start = mirror ? uvMax : uvMin;
    const float end = mirror ? uvMin : uvMax;
    const float first = mirror ? after : before;
    const float last = mirror ? before : after;
    float nearEdge = original * first;
    float farEdge = length - original * last;
    if (nearEdge > farEdge) {
        nearEdge = farEdge = length * 0.5f;
    }

    return {{0, nearEdge, farEdge, length},
            {start, start + (end - start) * first, end - (end - start) * last, end}};
}

} // namespace

Result<void> PaintList::RecordGradient(const Geometry& geometry, Span<const GradientStop> stops,
                                       GradientAxis axis, Vec4 cornerRadius, int32 layer) noexcept {
    const Vec2 size = geometry.size;
    if (stops.Size() < 2 || axis == GradientAxis::None || !size.IsFinite() || size.x < 0 ||
        size.y < 0 || !cornerRadius.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize i = 0; i < stops.Size(); ++i) {
        const GradientStop& stop = stops[i];
        if (!math::IsFinite(stop.position) || stop.position < 0 || stop.position > 1 ||
            !stop.color.IsFinite() || (i > 0 && stop.position < stops[i - 1].position)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const bool horizontal = axis == GradientAxis::Horizontal;
    const float length = horizontal ? size.x : size.y;
    const bool rounded = cornerRadius != Vec4{};
    for (usize i = 1; i < stops.Size(); ++i) {
        const float from = stops[i - 1].position;
        const float to = stops[i].position;
        if (to <= from) {
            continue;
        }

        PaintBox box;
        box.layer = layer;
        box.color = stops[i - 1].color;
        box.endColor = stops[i].color;
        box.gradientAxis = axis;
        const Vec2 offset = horizontal ? Vec2{from * length, 0} : Vec2{0, from * length};
        const Vec2 extent =
            horizontal ? Vec2{(to - from) * length, size.y} : Vec2{size.x, (to - from) * length};
        box.geometry = geometry.MakeChild(extent, {1, 0, 0, 1, offset.x, offset.y}, {}, {});
        if (rounded) {
            // 칸마다 전체 모양의 UV 구간이다(둥근 상자 자르기와 같은 방식 — 25.2절).
            box.roundedBox = true;
            box.roundedSize = size;
            box.cornerRadius = cornerRadius;
            box.uvStart = horizontal ? Vec2{from, 0} : Vec2{0, from};
            box.uvEnd = horizontal ? Vec2{to, 1} : Vec2{1, to};
        }

        auto added = RecordBox(box);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PaintList::RecordBrush(const Geometry& geometry, const Brush& brush, LinearColor color,
                                    int32 layer) noexcept {
    // 벡터 brush는 resolver가 없으면 아무것도 그리지 않으므로(창·GPU 없는 기록) 그림자만 남기지
    // 않는다.
    const bool unresolvedVector = brush.mode == BrushMode::Image && !brush.vectorImage.IsNull() &&
                                  brush.material.IsNull() && vectorImages_ == nullptr;
    if (!brush.shadow.IsVisible() || brush.mode == BrushMode::None || unresolvedVector) {
        return RecordBrushRegion(geometry, brush, color, layer, {{}, geometry.size});
    }

    // 그림자는 brush 앞이다. brush 기록이 실패하면 그림자도 걷어 목록을 그대로 둔다.
    if (!brush.IsValid() || !color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Vec4 radii{};
    if (brush.mode == BrushMode::RoundedBox) {
        const float half = geometry.size.y * 0.5f;
        radii = brush.outline.rounding == BrushRounding::HalfHeight ? Vec4{half, half, half, half}
                                                                    : brush.outline.cornerRadii;
    }

    // 그림자 색은 brush tint와 무관하고, 부르는 쪽 색의 알파(위젯 색·불투명도)만 받는다.
    PaintBoxShadow shadow = brush.shadow;
    shadow.color.a *= color.a;
    const usize before = boxes_.Size();
    auto shadowed = RecordBoxShadow(geometry, radii, shadow, layer);
    if (!shadowed) {
        return shadowed;
    }

    auto added = RecordBrushRegion(geometry, brush, color, layer, {{}, geometry.size});
    if (!added) {
        (void)boxes_.TryResize(before);
    }

    return added;
}

namespace {

// 그림자 상자 모서리 반경이다(CSS Backgrounds 3 "spread radius" — 각진 모서리는 각진 채로,
// 작은 반경은 spread보다 덜 키워 둥근 상자가 갑자기 커지지 않게).
float SpreadCornerRadius(float radius, float spread) noexcept {
    if (spread < 0) {
        return math::Max(0.0f, radius + spread);
    }

    if (radius == 0) {
        return 0.0f;
    }

    if (radius >= spread) {
        return radius + spread;
    }

    const float ratio = radius / spread - 1;
    return radius + spread * (1 + ratio * ratio * ratio);
}

} // namespace

Result<void> PaintList::RecordBoxShadow(const Geometry& geometry, Vec4 radii,
                                        const PaintBoxShadow& shadow, int32 layer) noexcept {
    const Vec2 size = geometry.size;
    if (!shadow.IsValid() || !radii.IsFinite() || radii.x < 0 || radii.y < 0 || radii.z < 0 ||
        radii.w < 0 || !size.IsFinite() || size.x < 0 || size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float spread = shadow.spread;
    const Vec2 shadowSize{size.x + 2 * spread, size.y + 2 * spread};
    if (!shadow.IsVisible() || !(shadowSize.x > 0) || !(shadowSize.y > 0)) {
        return Result<void>::Success();
    }

    // 그리는 사각형은 그림자 상자를 사방 ceil(3σ) 넓힌 것이고, UV는 그림자 상자 기준이다(0..1
    // 밖까지 — 셰이더가 그림자 상자 로컬 좌표 = 크기 × UV로 쓴다).
    const float sigma = shadow.Sigma();
    const float pad = math::Ceil(BoxShadowSigmaExtent * sigma);
    const Vec2 origin{shadow.offset.x - spread - pad, shadow.offset.y - spread - pad};
    const Vec2 extent{shadowSize.x + 2 * pad, shadowSize.y + 2 * pad};
    if (!origin.IsFinite() || !extent.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PaintBox box;
    box.layer = layer;
    box.color = shadow.color;
    box.geometry = geometry.MakeChild(extent, {1, 0, 0, 1, origin.x, origin.y}, {}, {});
    box.roundedBox = true;
    box.roundedSize = shadowSize;
    box.cornerRadius = {SpreadCornerRadius(radii.x, spread), SpreadCornerRadius(radii.y, spread),
                        SpreadCornerRadius(radii.z, spread), SpreadCornerRadius(radii.w, spread)};
    box.uvStart = {-pad / shadowSize.x, -pad / shadowSize.y};
    box.uvEnd = {1 + pad / shadowSize.x, 1 + pad / shadowSize.y};
    box.shadowSigma = sigma;
    box.shadowOffset = shadow.offset;
    box.shadowSpread = spread;
    box.shadowSourceRadius = radii;
    return RecordBox(box);
}

Result<void> PaintList::RecordBrushRegion(const Geometry& geometry, const Brush& brush,
                                          LinearColor color, int32 layer,
                                          Box2<float> region) noexcept {
    if (!region.min.IsFinite() || !region.max.IsFinite() || region.min.x > region.max.x ||
        region.min.y > region.max.y) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!brush.IsValid() || !geometry.size.IsFinite() || geometry.size.x < 0 ||
        geometry.size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const LinearColor tint = color * brush.tint;
    if (!tint.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (brush.mode == BrushMode::None || geometry.size.x == 0 || geometry.size.y == 0) {
        return Result<void>::Success();
    }

    PaintBox box{geometry, tint, layer};
    box.resource = brush.material.IsNull() ? brush.resource : SlotHandle{};
    box.material = brush.material;
    box.materialSize = geometry.size;
    const bool crop = region.min != Vec2{} || region.max != geometry.size;
    const auto addPiece = [&](Vec2 origin) noexcept -> Result<void> {
        if (crop) {
            const auto extent = box.geometry.size;
            const Vec2 start{math::Max(origin.x, region.min.x), math::Max(origin.y, region.min.y)};
            const Vec2 end{math::Min(origin.x + extent.x, region.max.x),
                           math::Min(origin.y + extent.y, region.max.y)};
            if (end.x <= start.x || end.y <= start.y) {
                return Result<void>::Success();
            }

            const auto uv = box.uvStart;
            const auto span = box.uvEnd - uv;
            box.uvStart = uv + Vec2{span.x * ((start.x - origin.x) / extent.x),
                                    span.y * ((start.y - origin.y) / extent.y)};
            box.uvEnd = uv + Vec2{span.x * ((end.x - origin.x) / extent.x),
                                  span.y * ((end.y - origin.y) / extent.y)};
            box.geometry = geometry.MakeChild(end - start, {1, 0, 0, 1, start.x, start.y}, {}, {});
            origin = start;
        }

        box.materialOrigin = origin;
        return RecordBox(box);
    };
    if (brush.mode == BrushMode::RoundedBox) {
        // 상자 전체 크기와 반경을 싣고, 잘라낸 조각은 UV 부분 구간으로 같은 모양을 유지한다.
        const float half = geometry.size.y * 0.5f;
        box.roundedBox = true;
        box.roundedSize = geometry.size;
        box.cornerRadius = brush.outline.rounding == BrushRounding::HalfHeight
                               ? Vec4{half, half, half, half}
                               : brush.outline.cornerRadii;
        box.outlineWidth = brush.outline.width;
        box.outlineColor = brush.outline.color;
        if (!brush.material.IsNull() || !brush.resource.IsNull()) {
            // 머티리얼 TexCoord 0과 텍스처 좌표는 Image처럼 brush uv·mirror다(UE ElementBatcher
            // 사각형 경로). 모양은 정점 로컬 uv(material.xy)로 정하므로 단색 상자처럼 0..1에 묶이지
            // 않는다.
            const Box2<float> uv = brush.uv;
            box.uvStart = {brush.mirrorX ? uv.max.x : uv.min.x,
                           brush.mirrorY ? uv.max.y : uv.min.y};
            box.uvEnd = {brush.mirrorX ? uv.min.x : uv.max.x, brush.mirrorY ? uv.min.y : uv.max.y};
        }

        return addPiece({});
    }

    if (brush.mode == BrushMode::Image) {
        Box2<float> uv = brush.uv;
        if (!brush.vectorImage.IsNull() && brush.material.IsNull()) {
            // 벡터 brush: 그릴 화소 크기로 래스터화한 자리로 바꾼다(17.2절). 화소 크기는 로컬 크기
            // x 누적 변환의 두 열 길이를 반올림한 것이다(UE FVectorCacheKey의 IntPoint()도
            // RoundToInt32로 반올림한다 — float 오차로 1 px 큰 래스터가 생기지 않는다).
            if (vectorImages_ == nullptr) {
                return Result<void>::Success();
            }

            const AffineTransform2D& render = geometry.render;
            const float scaleX = math::Sqrt(render.m00 * render.m00 + render.m10 * render.m10);
            const float scaleY = math::Sqrt(render.m01 * render.m01 + render.m11 * render.m11);
            const float drawnWidth = geometry.size.x * scaleX;
            const float drawnHeight = geometry.size.y * scaleY;
            if (!math::IsFinite(drawnWidth) || !math::IsFinite(drawnHeight)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const float limit = static_cast<float>(MaxVectorImagePixels);
            const float width = math::Clamp(math::Round(drawnWidth), 1.0f, limit);
            const float height = math::Clamp(math::Round(drawnHeight), 1.0f, limit);
            auto resolved = vectorImages_->Resolve(brush.vectorImage, static_cast<uint32>(width),
                                                   static_cast<uint32>(height));
            if (!resolved) {
                return Result<void>::Failure(resolved.Error());
            }

            // brush uv는 래스터 자리 안의 부분 범위다(래스터 brush와 같은 뜻).
            const Box2<float>& slot = resolved.Value().uv;
            const Vec2 span = slot.max - slot.min;
            box.resource = resolved.Value().resource;
            // 조각이 아닌 brush 전체면 래스터 화소 크기를 실어 DrawBatch가 텍셀 1:1로 놓게
            // 한다(52.2절 4).
            if (!crop) {
                box.snapSize = {width, height};
            }

            uv = {{slot.min.x + span.x * brush.uv.min.x, slot.min.y + span.y * brush.uv.min.y},
                  {slot.min.x + span.x * brush.uv.max.x, slot.min.y + span.y * brush.uv.max.y}};
        }

        box.uvStart = {brush.mirrorX ? uv.max.x : uv.min.x, brush.mirrorY ? uv.max.y : uv.min.y};
        box.uvEnd = {brush.mirrorX ? uv.min.x : uv.max.x, brush.mirrorY ? uv.min.y : uv.max.y};
        return addPiece({});
    }

    // 일부 조각만 목록에 남지 않도록 필요한 공간을 먼저 확보한다.
    if (boxes_.Size() > MaxSize - NineSlicePieceCount) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    auto reserved = boxes_.TryEnsureCapacity(boxes_.Size() + NineSlicePieceCount);
    if (!reserved) {
        return reserved;
    }

    const auto x = Slice(geometry.size.x, brush.imageSize.x, brush.margin.x, brush.margin.z,
                         brush.uv.min.x, brush.uv.max.x, brush.mirrorX);
    const auto y = Slice(geometry.size.y, brush.imageSize.y, brush.margin.y, brush.margin.w,
                         brush.uv.min.y, brush.uv.max.y, brush.mirrorY);
    for (usize row = 0; row < NineSliceAxisCount; ++row) {
        for (usize col = 0; col < NineSliceAxisCount; ++col) {
            if (brush.mode == BrushMode::Border && row == 1 && col == 1) {
                continue;
            }

            const Vec2 size{x.positions[col + 1] - x.positions[col],
                            y.positions[row + 1] - y.positions[row]};
            if (size.x <= 0 || size.y <= 0) {
                continue;
            }

            const AffineTransform2D offset{1, 0, 0, 1, x.positions[col], y.positions[row]};
            box.geometry = geometry.MakeChild(size, offset, {}, {});
            box.uvStart = {x.uvs[col], y.uvs[row]};
            box.uvEnd = {x.uvs[col + 1], y.uvs[row + 1]};
            auto added = addPiece({x.positions[col], y.positions[row]});
            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PaintList::RecordClip(const Geometry& geometry, ClipOptions options) noexcept {
    if (!geometry.size.IsFinite() || geometry.size.x < 0 || geometry.size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ClipZone zone = TransformedZone(geometry.render, geometry.size);
    if (!IsFiniteZone(zone)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 교차하는 clip은 바로 위 상태가, 교차 없는 clip은 그 상태의 장벽이 부모다(48.2.2절 — UE
    // GetPreviousClippingState). 장벽이 없으면 부모 없이 시작한다.
    const bool hasTop = !clips_.IsEmpty();
    const ClipState top = hasTop ? clips_[clips_.Size() - 1] : ClipState{};
    ClipState parent = top;
    bool hasParent = hasTop;
    if (!options.intersect) {
        hasParent = hasTop && top.hasBarrier;
        parent = ClipState{};
        if (hasParent) {
            parent.bounds = top.barrier.bounds;
            parent.empty = top.barrier.empty;
            parent.zoneFirst = top.barrier.zoneFirst;
            parent.zoneCount = top.barrier.zoneCount;
        }
    }

    const usize zoneMark = zones_.Size();
    ClipState state;
    if (IsAxisAlignedZone(zone)) {
        // 축 정렬 clip은 부모와 교차한 scissor 사각형이다. 부모가 zone 목록이면 목록은 그대로
        // 물려받는다(45.7절 SH-F4 1항 — UE는 사각형도 zone으로 붙이지만 scissor가 같은 영역을
        // 자르므로 stencil 쓰기를 늘리지 않는다).
        state.bounds = AlignedZoneRect(zone);
        if (hasParent) {
            state.bounds = IntersectBounds(state.bounds, parent.bounds);
            state.empty = parent.empty;
            state.zoneFirst = parent.zoneFirst;
            state.zoneCount = parent.zoneCount;
        }

        state.empty = state.empty || IsEmptyBounds(state.bounds);
    } else {
        auto made = MakeZoneState(hasParent ? &parent : nullptr, zone);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        state = made.Value();
    }

    // 넓이 0인 clip은 회전해도 경계 상자가 0이 아닐 수 있다. 아무것도 통과시키지 않으므로 빈
    // clip이다.
    if (geometry.size.x == 0 || geometry.size.y == 0) {
        state.empty = true;
    }

    // 바깥 범위(48.2.3절 — UE Clipping.cpp 236–258행): 교차 없는 clip은 장벽 위 clip을 모두
    // 건너뛰므로 장벽의 값(장벽이 없으면 "장벽만")을, 그 밖은 always여도 위 상태의 값을 갖는다.
    if (!options.intersect) {
        state.outerBarrierOnly = hasTop && top.hasBarrier ? top.barrierOuterBarrierOnly : true;
    } else {
        state.outerBarrierOnly = hasTop && top.outerBarrierOnly;
    }

    // 장벽: always면 자기 결과, 아니면 위 상태의 장벽을 물려받는다.
    state.always = options.always;
    if (options.always) {
        state.hasBarrier = true;
        state.barrierOuterBarrierOnly = state.outerBarrierOnly;
        state.barrier = ClipRegion{state.bounds, state.empty, state.zoneFirst, state.zoneCount};
    } else if (hasTop) {
        state.hasBarrier = top.hasBarrier;
        state.barrierOuterBarrierOnly = top.barrierOuterBarrierOnly;
        state.barrier = top.barrier;
    }

    auto pushed = clips_.TryPushBack(state);
    if (!pushed) {
        (void)zones_.TryResize(zoneMark);
    }

    return pushed;
}

Result<void> PaintList::AppendZoneList(uint32 ownFirst, uint32 ownCount, Span<const ClipZone> extra,
                                       uint32& first, uint32& count) noexcept {
    if (ownFirst > zones_.Size() || ownCount > zones_.Size() - ownFirst) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize total = static_cast<usize>(ownCount) + extra.Size();
    if (total > MaxClipZones || zones_.Size() > NumericLimits<uint32>::Max() - total) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    // 앞 목록이 풀 끝에 있으면(중첩 PushClip의 흔한 경우) 그 뒤에 이어 붙이면 된다.
    const bool atEnd = ownCount == 0 || static_cast<usize>(ownFirst) + ownCount == zones_.Size();
    const usize start = atEnd && ownCount != 0 ? ownFirst : zones_.Size();
    auto reserved = zones_.TryEnsureCapacity(zones_.Size() + (atEnd ? extra.Size() : total));
    if (!reserved) {
        return reserved;
    }

    if (!atEnd) {
        for (uint32 index = 0; index < ownCount; ++index) {
            const ClipZone copied = zones_[ownFirst + index];
            (void)zones_.TryPushBack(copied);
        }
    }

    for (const ClipZone& zone : extra) {
        (void)zones_.TryPushBack(zone);
    }

    first = static_cast<uint32>(start);
    count = static_cast<uint32>(total);
    return Result<void>::Success();
}

Result<PaintList::ClipState> PaintList::MakeZoneState(const ClipState* parent,
                                                      const ClipZone& zone) noexcept {
    // UE CreateClippingState: 부모가 없으면 [zone], scissor면 [부모 사각형, zone], zone 목록이면
    // [부모 목록..., zone]이다.
    ClipZone extra[2];
    usize extraCount = 0;
    uint32 ownFirst = 0;
    uint32 ownCount = 0;
    if (parent && parent->zoneCount != 0) {
        ownFirst = parent->zoneFirst;
        ownCount = parent->zoneCount;
    } else if (parent) {
        extra[extraCount++] = RectZone(parent->bounds);
    }

    extra[extraCount++] = zone;
    ClipState state;
    auto appended = AppendZoneList(ownFirst, ownCount, Span<const ClipZone>(extra, extraCount),
                                   state.zoneFirst, state.zoneCount);
    if (!appended) {
        return Result<ClipState>::Failure(appended.Error());
    }

    state.bounds = zone.Bounds();
    if (parent) {
        state.bounds = IntersectBounds(state.bounds, parent->bounds);
        state.empty = parent->empty;
    }

    state.empty = state.empty || IsEmptyBounds(state.bounds);
    return Result<ClipState>::Success(state);
}

Result<void> PaintList::PushRecordedClip(const ClipState& state, Span<const ClipZone> zones,
                                         Span<const ClipZone> barrierZones) noexcept {
    ClipState pushed = state;
    const usize zoneMark = zones_.Size();
    if (!zones.IsEmpty()) {
        auto appended = AppendZoneList(0, 0, zones, pushed.zoneFirst, pushed.zoneCount);
        if (!appended) {
            return appended;
        }
    } else {
        pushed.zoneFirst = 0;
        pushed.zoneCount = 0;
    }

    if (pushed.hasBarrier && !barrierZones.IsEmpty()) {
        auto appended =
            AppendZoneList(0, 0, barrierZones, pushed.barrier.zoneFirst, pushed.barrier.zoneCount);
        if (!appended) {
            (void)zones_.TryResize(zoneMark);
            return appended;
        }
    } else {
        pushed.barrier.zoneFirst = 0;
        pushed.barrier.zoneCount = 0;
    }

    auto added = clips_.TryPushBack(pushed);
    if (!added) {
        (void)zones_.TryResize(zoneMark);
    }

    return added;
}

Span<const ClipZone> PaintList::ClipZones() const noexcept {
    return zones_.View();
}

void PaintList::PopClip() noexcept {
    if (!clips_.IsEmpty()) {
        (void)clips_.TryRemoveAt(clips_.Size() - 1);
    }
}

Span<const PaintBox> PaintList::Boxes() const noexcept {
    return boxes_.View();
}

float PaintList::InheritedOpacity() const noexcept {
    return opacity_;
}

void PaintList::SetVectorImageResolver(VectorImageResolver* resolver) noexcept {
    vectorImages_ = resolver;
}

VectorImageResolver* PaintList::GetVectorImageResolver() const noexcept {
    return vectorImages_;
}

void PaintList::SetRootForeground(LinearColor color) noexcept {
    foreground_ = color;
}

void PaintList::SetTheme(const ThemeColors* theme, uint64 revision) noexcept {
    theme_ = theme;
    themeRevision_ = revision;
}

uint64 PaintList::ThemeRevision() const noexcept {
    return themeRevision_;
}

const ThemeColors& PaintList::Theme() const noexcept {
    return theme_ ? *theme_ : DefaultThemeColors();
}

LinearColor PaintList::ForegroundColor() const noexcept {
    return foreground_;
}

bool PaintList::IsDisabled() const noexcept {
    return disabled_;
}

bool PaintList::IsDisabledEffect() const noexcept {
    return disabled_ && !disabledExempt_;
}

bool PaintList::IsPixelSnapping() const noexcept {
    return pixelSnap_;
}

StyleColorContext PaintList::ColorContext() const noexcept {
    return {foreground_, foreground_};
}

void PaintList::SetFrameTime(const FrameTime& time) noexcept {
    frameTime_ = time;
}

const FrameTime& PaintList::GetFrameTime() const noexcept {
    return frameTime_;
}

Span<const PaintPoint> PaintList::Points() const noexcept {
    return points_.View();
}

Span<const GlassPaint> PaintList::Glass() const noexcept {
    return glass_.View();
}

PaintRecordPools PaintList::Pools() const noexcept {
    return {points_.View(), glass_.View(), zones_.View()};
}

namespace {

// 거리장 모양은 반경을 쓰지 않는다(43.8절 4 — 0이 아니면 무시하지 않고 거부한다).
bool HasGlassCornerRadius(const GlassShape& shape) noexcept {
    const Vec4 radius = shape.cornerRadius;
    return radius.x != 0 || radius.y != 0 || radius.z != 0 || radius.w != 0;
}

// 쿠킹 거리장 텍스처 모양의 거리장 자리를 만든다(43.8절 16). 오류: 반경·크기·여백이 잘못되면
// InvalidArgument.
Result<GlassShapeField> TextureGlassField(const GlassShape& shape) noexcept {
    using ResultType = Result<GlassShapeField>;
    if (HasGlassCornerRadius(shape)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 쿠킹 거리장은 (content + 2·spread) 크기이고 그림은 둘레 spread를 뺀 안쪽이다(43.8절 16).
    const GlassFieldTexture& texture = shape.fieldTexture;
    const Vec2 content = texture.contentSize;
    const float spread = texture.spreadPixels;
    if (!content.IsFinite() || content.x <= 0 || content.y <= 0 || !math::IsFinite(spread) ||
        spread <= 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const Vec2 size = shape.rect.Size();
    const Vec2 total = content + Vec2{2 * spread, 2 * spread};
    GlassShapeField field;
    field.resource = texture.texture;
    field.uv = {{spread / total.x, spread / total.y},
                {(spread + content.x) / total.x, (spread + content.y) / total.y}};
    // 늘린 rect는 축마다 배율이 다르다(43.10절 7).
    field.distanceScale = {size.x / content.x, size.y / content.y};
    field.spreadPixels = spread;
    if (!field.distanceScale.IsFinite()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    return ResultType::Success(field);
}

} // namespace

Result<void> PaintList::RecordGlass(const Geometry& geometry, const GlassPaint& paint,
                                    int32 layer) noexcept {
    const Vec4 radius = paint.shape.cornerRadius;
    const auto unit = [](float value) noexcept {
        return math::IsFinite(value) && value >= 0 && value <= 1;
    };
    if (!IsValidGlassStyle(paint.style) || !radius.IsFinite() || radius.x < 0 || radius.y < 0 ||
        radius.z < 0 || radius.w < 0 || !unit(paint.opacity) || !unit(paint.shape.opacity) ||
        !geometry.size.IsFinite() || geometry.size.x < 0 || geometry.size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 그룹 멤버는 그룹 공간의 사각형과 공간을 준다(43.7절 2). 혼자면 자기 geometry가 공간이다.
    const AffineTransform2D& space = paint.space.render;
    const bool spaceFinite = math::IsFinite(space.m00) && math::IsFinite(space.m01) &&
                             math::IsFinite(space.m10) && math::IsFinite(space.m11) &&
                             math::IsFinite(space.tx) && math::IsFinite(space.ty);
    if (paint.group != NoGlassGroup &&
        (!paint.shape.rect.IsValid() || !paint.space.size.IsFinite() || !spaceFinite)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (glass_.Size() >= NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    GlassPaint recorded = paint;
    if (paint.group == NoGlassGroup) {
        recorded.shape.rect = {{0, 0}, geometry.size};
        recorded.space = geometry;
    }

    // 거리장 출처는 하나다(43.8절 16 — 둘이면 어느 것을 쓸지 뜻이 둘이다).
    const bool imageShape = !paint.shape.fieldImage.IsNull();
    const bool textureShape = !paint.shape.fieldTexture.texture.IsNull();
    if (imageShape && textureShape) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    recorded.shape.field = {};
    if (imageShape || textureShape) {
        auto field = imageShape ? ResolveGlassField(recorded) : TextureGlassField(recorded.shape);
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        recorded.shape.field = field.Value();
    }

    recorded.opacity *= disabled_ && !disabledExempt_ ? opacity_ * DisabledEffectOpacity : opacity_;
    const usize index = glass_.Size();
    auto pushed = glass_.TryPushBack(recorded);
    if (!pushed) {
        return pushed;
    }

    PaintBox box{geometry, {1, 1, 1, 1}, layer};
    box.operation = PaintOperation::Glass;
    box.cornerRadius = radius;
    box.glassIndex = static_cast<uint32>(index);
    auto added = RecordBox(box);
    if (!added) {
        (void)glass_.TryResize(index);
    }

    return added;
}

Result<GlassShapeField> PaintList::ResolveGlassField(const GlassPaint& paint) noexcept {
    using ResultType = Result<GlassShapeField>;
    const GlassShape& shape = paint.shape;
    if (HasGlassCornerRadius(shape)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (vectorImages_ == nullptr) {
        return ResultType::Failure(ErrorCode::Unsupported);
    }

    // 그린 화소 크기는 벡터 brush와 같다(rect 크기 x 공간 render 두 열 길이, 반올림). 아래에서
    // 단위로 올린다.
    const AffineTransform2D& render = paint.space.render;
    const float scaleX = math::Sqrt(render.m00 * render.m00 + render.m10 * render.m10);
    const float scaleY = math::Sqrt(render.m01 * render.m01 + render.m11 * render.m11);
    const Vec2 size = shape.rect.Size();
    const float drawnWidth = size.x * scaleX;
    const float drawnHeight = size.y * scaleY;
    const float reach = paint.style.mergeDistance * math::Max(scaleX, scaleY);
    if (!math::IsFinite(drawnWidth) || !math::IsFinite(drawnHeight) || !math::IsFinite(reach)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 안쪽 거리는 그림 전체에서 정확하고, 띠는 바깥(합칠 거리·안티에일리어싱)만 담는다(43.10절 9).
    const uint32 spread = static_cast<uint32>(
        math::Clamp(math::Ceil(reach) + static_cast<float>(GlassFieldSpreadMarginPixels),
                    static_cast<float>(MinGlassFieldSpreadPixels),
                    static_cast<float>(MaxGlassFieldSpreadPixels)));
    // 화소 크기는 GlassFieldSizeStepPixels 배수로 올린다(43.10절 8 — 크기 애니메이션이 프레임마다
    // 거리장을 새로 만들지 않게).
    const float limit = static_cast<float>(MaxVectorImagePixels - 2 * spread);
    const float step = static_cast<float>(GlassFieldSizeStepPixels);
    const auto quantize = [&](float drawn) noexcept {
        return math::Clamp(math::Ceil(math::Round(drawn) / step) * step, step, limit);
    };
    const float width = quantize(drawnWidth);
    const float height = quantize(drawnHeight);
    auto resolved = vectorImages_->ResolveDistanceField(
        shape.fieldImage, static_cast<uint32>(width), static_cast<uint32>(height), spread);
    if (!resolved) {
        return ResultType::Failure(resolved.Error());
    }

    GlassShapeField field;
    field.resource = resolved.Value().resource;
    field.uv = resolved.Value().uv;
    field.distanceScale = {size.x / width, size.y / height};
    field.spreadPixels = static_cast<float>(resolved.Value().spreadPixels);
    return ResultType::Success(field);
}

Result<void> PaintList::AddPointRecord(const Geometry& geometry, Span<const Vec2> points,
                                       Span<const LinearColor> colors, PaintBox&& record) noexcept {
    if (points_.Size() > NumericLimits<uint32>::Max() - points.Size()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    auto reserved = points_.TryEnsureCapacity(points_.Size() + points.Size());
    if (!reserved) {
        return reserved;
    }

    const usize offset = points_.Size();
    for (usize i = 0; i < points.Size(); ++i) {
        (void)points_.TryPushBack({.position = points[i],
                                   .color = colors.IsEmpty() ? LinearColor{1, 1, 1, 1} : colors[i],
                                   .uv = {}});
    }

    return AddPooledRecord(geometry, offset, Move(record));
}

Result<void> PaintList::AddPooledRecord(const Geometry& geometry, usize offset,
                                        PaintBox&& record) noexcept {
    record.geometry = geometry;
    record.pointOffset = static_cast<uint32>(offset);
    record.pointCount = static_cast<uint32>(points_.Size() - offset);
    auto added = RecordBox(record);
    if (!added) {
        (void)points_.TryResize(offset);
    }

    return added;
}

Result<void> PaintList::TryAddSpline(const Geometry& geometry, const CubicSpline& spline,
                                     const LineStyle& style, int32 layer) noexcept {
    if (!spline.IsFinite() || !style.pointColors.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Geometry spaced;
    const Geometry& target = Spaced(geometry, spaced);
    const float scale = detail::LineTransformScale(target.render);
    if (scale <= 0) {
        // 크기가 없는 그림이다(선도 그리지 않는다).
        return Result<void>::Success();
    }

    Array<Vec2> points(points_.GetAllocator());
    if (auto flattened = FlattenCubicSpline(spline, SplineFlatnessPixels / scale, points);
        !flattened) {
        return flattened;
    }

    return RecordLines(target, points.View(), style, layer);
}

Result<void> PaintList::RecordLines(const Geometry& geometry, Span<const Vec2> points,
                                    const LineStyle& style, int32 layer) noexcept {
    if (!math::IsFinite(style.thickness) || style.thickness < 0 || !style.color.IsFinite() ||
        !math::IsFinite(style.dashLength) || style.dashLength < 0 ||
        !math::IsFinite(style.dashOffset) || points.Size() > MaxPaintLinePoints ||
        (!style.pointColors.IsEmpty() && style.pointColors.Size() != points.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize i = 0; i < points.Size(); ++i) {
        if (!points[i].IsFinite() ||
            (!style.pointColors.IsEmpty() && !style.pointColors[i].IsFinite())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (points.Size() < 2) {
        return Result<void>::Success();
    }

    PaintBox record;
    record.color = style.color;
    record.layer = layer;
    record.kind = PaintBoxKind::Lines;
    record.lineThickness = style.thickness;
    record.lineAntialias = style.antialias;
    record.dashLength = style.dashLength;
    record.dashOffset = style.dashOffset;
    return AddPointRecord(geometry, points, style.pointColors, Move(record));
}

Result<void> PaintList::RecordTriangles(const Geometry& geometry, Span<const Vec2> vertices,
                                        LinearColor color, int32 layer) noexcept {
    if (vertices.Size() % 3 != 0 || vertices.Size() > MaxPaintLinePoints || !color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Vec2& vertex : vertices) {
        if (!vertex.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (vertices.IsEmpty()) {
        return Result<void>::Success();
    }

    PaintBox record;
    record.color = color;
    record.layer = layer;
    record.kind = PaintBoxKind::Mesh;
    return AddPointRecord(geometry, vertices, {}, Move(record));
}

Result<void> PaintList::RecordMesh(const Geometry& geometry, Span<const PaintPoint> points,
                                   const PaintMesh& mesh, int32 layer) noexcept {
    if (points.Size() % 3 != 0 || points.Size() > MaxPaintLinePoints || !mesh.color.IsFinite() ||
        (!mesh.resource.IsNull() && !mesh.material.IsNull())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PaintPoint& point : points) {
        if (!point.position.IsFinite() || !point.color.IsFinite() || !point.uv.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (points.IsEmpty()) {
        return Result<void>::Success();
    }

    if (points_.Size() > NumericLimits<uint32>::Max() - points.Size()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    auto reserved = points_.TryEnsureCapacity(points_.Size() + points.Size());
    if (!reserved) {
        return reserved;
    }

    const usize offset = points_.Size();
    for (const PaintPoint& point : points) {
        (void)points_.TryPushBack(point);
    }

    PaintBox record;
    record.color = mesh.color;
    record.layer = layer;
    record.kind = PaintBoxKind::Mesh;
    record.resource = mesh.resource;
    record.material = mesh.material;
    record.blend = mesh.blend;
    return AddPooledRecord(geometry, offset, Move(record));
}

Result<void> PaintList::AppendBoxesWithPools(Span<const PaintBox> boxes,
                                             const PaintRecordPools& pools, float glassOpacity,
                                             bool zonesInPlace) noexcept {
    const Span<const PaintPoint> points = pools.points;
    auto reserved = boxes_.TryEnsureCapacity(boxes_.Size() + boxes.Size());
    if (!reserved) {
        return reserved;
    }

    // 같은 zone 목록을 가리키는 연속 기록은 옮긴 목록 하나를 함께 쓴다(같은 clip 아래 형제).
    bool haveLastZones = false;
    uint32 lastSourceFirst = 0;
    uint32 lastSourceCount = 0;
    uint32 lastFirst = 0;
    for (PaintBox box : boxes) {
        if (box.clipZoneCount != 0 && !zonesInPlace) {
            if (box.clipZoneFirst > pools.clipZones.Size() ||
                box.clipZoneCount > pools.clipZones.Size() - box.clipZoneFirst) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (!haveLastZones || lastSourceFirst != box.clipZoneFirst ||
                lastSourceCount != box.clipZoneCount) {
                uint32 count = 0;
                auto copied = AppendZoneList(
                    0, 0, pools.clipZones.Slice(box.clipZoneFirst, box.clipZoneCount), lastFirst,
                    count);
                if (!copied) {
                    return copied;
                }

                haveLastZones = true;
                lastSourceFirst = box.clipZoneFirst;
                lastSourceCount = box.clipZoneCount;
            }

            box.clipZoneFirst = lastFirst;
        }

        if (box.kind != PaintBoxKind::Box) {
            if (box.pointOffset > points.Size() ||
                box.pointCount > points.Size() - box.pointOffset) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const usize offset = points_.Size();
            auto copied = points_.TryAppend(points.Slice(box.pointOffset, box.pointCount));
            if (!copied) {
                return copied;
            }

            box.pointOffset = static_cast<uint32>(offset);
        }

        if (box.operation == PaintOperation::Glass) {
            if (box.glassIndex >= pools.glass.Size() ||
                glass_.Size() >= NumericLimits<uint32>::Max()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            GlassPaint glass = pools.glass[box.glassIndex];
            glass.opacity *= glassOpacity;
            const usize index = glass_.Size();
            auto copied = glass_.TryPushBack(glass);
            if (!copied) {
                return copied;
            }

            box.glassIndex = static_cast<uint32>(index);
        }

        (void)boxes_.TryPushBack(box);
    }

    return Result<void>::Success();
}

usize PaintList::PaintingElements() const noexcept {
    return paintingElements_;
}

void PaintList::Clear() noexcept {
    paintingElements_ = 0;
    opacity_ = 1;
    foreground_ = {1, 1, 1, 1};
    disabled_ = false;
    disabledExempt_ = false;
    pixelSnap_ = true;
    boxes_.Clear();
    clips_.Clear();
    zones_.Clear();
    points_.Clear();
    glass_.Clear();
    deferred_.Clear();
    deferredPopups_.Clear();
    resolvingDeferred_ = nullptr;
}

Result<void> PaintList::QueueDeferredPaint(const Element& element) noexcept {
    switch (element.GetPaintDeferral()) {
    case PaintDeferral::Content:
        return deferred_.TryPushBack(&element);
    case PaintDeferral::Popup:
        return deferredPopups_.TryPushBack(&element);
    case PaintDeferral::None:
        break;
    }

    Log::Error(LogUiPaintList,
               "A {Type} element without a paint deferral cannot be queued for deferred paint",
               element.GetType().name);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Span<const Element* const> PaintList::DeferredPaints() const noexcept {
    return deferred_.View();
}

Span<const Element* const> PaintList::DeferredPopupLayers() const noexcept {
    return deferredPopups_.View();
}

PaintList::RecordMark PaintList::Mark() const noexcept {
    return {boxes_.Size(), points_.Size(), glass_.Size(), zones_.Size()};
}

void PaintList::Rewind(const RecordMark& mark) noexcept {
    // 줄이기만 하므로 할당하지 않는다.
    (void)boxes_.TryResize(mark.boxes);
    (void)points_.TryResize(mark.points);
    (void)glass_.TryResize(mark.glass);
    (void)zones_.TryResize(mark.zones);
}

namespace {

// span이 owned 배열의 원소를 가리키는지다(빈 span은 아니다).
template <typename T, typename Owned>
bool PointsInto(Span<const T> span, Span<Owned> owned) noexcept {
    if (span.IsEmpty() || owned.IsEmpty()) {
        return false;
    }

    const auto begin = reinterpret_cast<uptr>(span.Data());
    const auto end = begin + span.Size() * sizeof(T);
    const auto ownedBegin = reinterpret_cast<uptr>(owned.Data());
    const auto ownedEnd = ownedBegin + owned.Size() * sizeof(T);
    return begin < ownedEnd && ownedBegin < end;
}

} // namespace

Result<void> PaintList::TryAppendRecorded(Span<const PaintBox> boxes,
                                          const PaintRecordPools& pools) noexcept {
    // 자기 배열을 넘기면 붙이는 동안 재할당이 그 span을 해제할 수 있다.
    if (PointsInto(boxes, boxes_.View()) || PointsInto(pools.points, points_.View()) ||
        PointsInto(pools.glass, glass_.View()) || PointsInto(pools.clipZones, zones_.View())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const RecordMark mark = Mark();
    auto appended = AppendRecorded(boxes, pools);
    if (!appended) {
        Rewind(mark);
    }

    return appended;
}

Result<void> PaintList::AppendRecorded(Span<const PaintBox> boxes,
                                       const PaintRecordPools& pools) noexcept {
    if (clips_.IsEmpty() && opacity_ == 1) {
        return AppendBoxesWithPools(boxes, pools, 1.0f);
    }

    if (boxes.Size() > MaxSize - boxes_.Size()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    auto reserved = boxes_.TryEnsureCapacity(boxes_.Size() + boxes.Size());
    if (!reserved) {
        return reserved;
    }

    const bool hasCurrent = !clips_.IsEmpty();
    const ClipState current = hasCurrent ? clips_[clips_.Size() - 1] : ClipState{};
    // 받는 쪽에서 입힐 영역이다(48.2.3절). "다 입힘" 기록은 지금 clip, "장벽만" 기록은 지금
    // 장벽이다. 장벽이 없으면 "장벽만" 기록은 자르지 않고 표시도 그대로다.
    const ClipRegion all{current.bounds, current.empty, current.zoneFirst, current.zoneCount};
    // 같은 (받는 영역, 기록 zone 목록)을 가리키는 연속 기록은 합친 목록 하나를 함께 쓴다.
    bool haveLastZones = false;
    bool lastBarrierOnly = false;
    uint32 lastSourceFirst = 0;
    uint32 lastSourceCount = 0;
    uint32 lastFirst = 0;
    uint32 lastCount = 0;
    for (PaintBox box : boxes) {
        if (box.operation == PaintOperation::Draw) {
            box.color.a *= opacity_;
            box.outlineColor.a *= opacity_;
            box.endColor.a *= opacity_;
        }

        const bool barrierOnly = box.outerBarrierOnly;
        const bool applies = hasCurrent && (!barrierOnly || current.hasBarrier);
        const ClipRegion& region = barrierOnly ? current.barrier : all;
        // zone 목록은 [받는 영역 목록..., 기록의 목록...]이다(45.7절 SH-F4 1항). 받는 영역이
        // scissor면 그 사각형은 아래 경계 교차가 맡는다.
        if (box.clipZoneCount != 0) {
            if (box.clipZoneFirst > pools.clipZones.Size() ||
                box.clipZoneCount > pools.clipZones.Size() - box.clipZoneFirst) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (!haveLastZones || lastBarrierOnly != barrierOnly ||
                lastSourceFirst != box.clipZoneFirst || lastSourceCount != box.clipZoneCount) {
                auto joined =
                    AppendZoneList(applies ? region.zoneFirst : 0, applies ? region.zoneCount : 0,
                                   pools.clipZones.Slice(box.clipZoneFirst, box.clipZoneCount),
                                   lastFirst, lastCount);
                if (!joined) {
                    return joined;
                }

                haveLastZones = true;
                lastBarrierOnly = barrierOnly;
                lastSourceFirst = box.clipZoneFirst;
                lastSourceCount = box.clipZoneCount;
            }

            box.clipZoneFirst = lastFirst;
            box.clipZoneCount = lastCount;
        } else if (applies) {
            box.clipZoneFirst = region.zoneFirst;
            box.clipZoneCount = region.zoneCount;
        }

        if (applies) {
            box.clip = box.hasClip ? IntersectBounds(box.clip, region.bounds) : region.bounds;
            box.hasClip = true;
            box.emptyClip = box.emptyClip || region.empty || IsEmptyBounds(box.clip);
            box.outerBarrierOnly =
                barrierOnly ? current.barrierOuterBarrierOnly : current.outerBarrierOnly;
        }

        auto appended = AppendBoxesWithPools({&box, 1}, pools, opacity_, true);
        if (!appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
