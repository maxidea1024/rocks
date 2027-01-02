#include "LineBuilder.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/LineStyle.h>

namespace rocks::ui::detail {

namespace {

// 길이 0으로 보는 값이다(UE SMALL_NUMBER).
constexpr float LineSmallNumber = 1.0e-8f;
constexpr float LineDegreesToRadians = 3.14159265358979f / 180.0f;
// UE AngleCosineLimit — DegreesToRadians((180 − MiterAngleLimit) × 0.5).
constexpr float LineAngleCosineLimit =
    (180.0f - LineMiterAngleLimitDegrees) * 0.5f * LineDegreesToRadians;
// 픽셀 맞춤 선의 최소 폭(픽셀)과 홀수 폭 선 중심의 픽셀 가운데 오프셋이다.
constexpr float LineMinSnappedPixels = 1.0f;
constexpr float LinePixelCenter = 0.5f;
// 맞춤 선분을 축 정렬로 보는 창 좌표 차이(픽셀)다.
constexpr float LineAxisTolerance = 1.0e-3f;

float Dot(Vec2 a, Vec2 b) noexcept {
    return a.x * b.x + a.y * b.y;
}

// UE GetRotated90 — (−Y, X).
Vec2 Rotated90(Vec2 v) noexcept {
    return {-v.y, v.x};
}

// UE ToDirectionAndLength — 길이가 0에 가까우면 방향·길이 0이다.
void DirectionAndLength(Vec2 delta, Vec2& direction, float& length) noexcept {
    const float squared = Dot(delta, delta);
    length = math::Sqrt(squared);
    if (length > LineSmallNumber) {
        direction = {delta.x / length, delta.y / length};
    } else {
        direction = {};
        length = 0;
    }
}

// UE GetMiterNormal — 두 선분의 이등분선 법선(반대 방향이면 아무 수직).
Vec2 MiterNormal(Vec2 inbound, Vec2 outbound) noexcept {
    const Vec2 sum{inbound.x + outbound.x, inbound.y + outbound.y};
    const float squared = Dot(sum, sum);
    if (squared > LineSmallNumber) {
        const float inverse = math::InvSqrt(squared);
        return {sum.x * inverse, sum.y * inverse};
    }

    return Rotated90(inbound);
}

LinearColor Lerp(LinearColor a, LinearColor b, float t) noexcept {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
            a.a + (b.a - a.a) * t};
}

// 정점을 창 좌표로 바꿔 붙이고 사각형 index를 만든다(UE AddQuadIndices 위상).
class GeometrySink {
public:
    GeometrySink(const AffineTransform2D& transform, Array<DrawVertex>& vertices,
                 Array<uint32>& indices) noexcept
        : transform_(transform), vertices_(vertices), indices_(indices) {
    }

    Result<void> Emit(Vec2 local, Vec2 uv, LinearColor color, Vec4 material = {}) noexcept {
        if (vertices_.Size() >= NumericLimits<uint32>::Max()) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        const Vec2 position = transform_.Apply(local);
        if (!position.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return vertices_.TryPushBack({position, uv, color, material});
    }

    // 마지막 정점 넷으로 사각형 하나다(UE: 1–3 / 0–2 위상, 삼각형 (n−3, n−1, n−2), (n−2, n−4,
    // n−3)).
    Result<void> Quad() noexcept {
        const auto count = static_cast<uint32>(vertices_.Size());
        const uint32 quad[] = {count - 3, count - 1, count - 2, count - 2, count - 4, count - 3};
        for (uint32 index : quad) {
            auto added = indices_.TryPushBack(index);
            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Index(uint32 index) noexcept {
        return indices_.TryPushBack(index);
    }

    uint32 VertexCount() const noexcept {
        return static_cast<uint32>(vertices_.Size());
    }

private:
    const AffineTransform2D& transform_;
    Array<DrawVertex>& vertices_;
    Array<uint32>& indices_;
};

// 안티에일리어싱 꺾은선 하나다(UE FLineBuilder::BuildLineGeometry — 점선은 바깥에서 나눈다).
class AntialiasedLine {
public:
    AntialiasedLine(GeometrySink& sink, float thickness, float scale) noexcept
        : sink_(sink), localHalfThickness_(thickness * 0.5f + LineFilterRadius / scale),
          localFilterRadius_(LineFilterRadius / scale),
          localCapLength_(LineFilterRadius / scale * 2.0f) {
    }

    Result<void> Build(Span<const Vec2> points, Span<const LinearColor> colors) noexcept {
        Vec2 position = points[0];
        Vec2 next = points[1];
        Vec2 direction;
        float length = 0;
        DirectionAndLength({next.x - position.x, next.y - position.y}, direction, length);
        Vec2 up = Scaled(Rotated90(direction), localHalfThickness_);
        auto built = StartCap(position, direction, length, up, colors[0]);
        const usize last = points.Size() - 1;
        for (usize i = 1; built && i < last; ++i) {
            const Vec2 lastDirection = direction;
            const Vec2 lastUp = up;
            const float lastLength = length;
            position = next;
            next = points[i + 1];
            DirectionAndLength({next.x - position.x, next.y - position.y}, direction, length);
            up = Scaled(Rotated90(direction), localHalfThickness_);
            // 마이터 선까지의 수직 거리와 선분 방향의 마이터 법선 성분이다.
            const Vec2 miter = MiterNormal(lastDirection, direction);
            const float distance = Dot(up, miter);
            const float dirDot = Dot(direction, miter);
            // 나눔 세 조건: 길이 0, 너무 날카로운 꺾임, 마이터가 이등분선을 넘음(짧은 선분).
            const float minLength = math::Min(lastLength, length);
            if (minLength > LineSmallNumber && dirDot >= LineAngleCosineLimit &&
                minLength * 0.5f * dirDot >= math::Abs(distance)) {
                const float parallel = distance / dirDot;
                const Vec2 miterUp{up.x - direction.x * parallel, up.y - direction.y * parallel};
                built =
                    sink_.Emit({position.x + miterUp.x, position.y + miterUp.y}, {1, 0}, colors[i]);
                if (built) {
                    built = sink_.Emit({position.x - miterUp.x, position.y - miterUp.y}, {-1, 0},
                                       colors[i]);
                }

                if (built) {
                    built = sink_.Quad();
                }
            } else {
                built = EndCap(position, lastDirection, lastLength, lastUp, colors[i]);
                if (built) {
                    built = StartCap(position, direction, length, up, colors[i]);
                }
            }
        }

        if (built) {
            built = EndCap(next, direction, length, up, colors[last]);
        }

        return built;
    }

private:
    static Vec2 Scaled(Vec2 v, float s) noexcept {
        return {v.x * s, v.y * s};
    }

    // 선분 시작을 덮는 사각형 캡이다(가운데를 넘지 않는다).
    Result<void> StartCap(Vec2 position, Vec2 direction, float length, Vec2 up,
                          LinearColor color) noexcept {
        if (length <= LineSmallNumber) {
            return Result<void>::Success();
        }

        const float inward = math::Min(localFilterRadius_, length * 0.5f);
        const float outward = inward - localCapLength_;
        const Vec2 in = Scaled(direction, inward);
        const Vec2 out = Scaled(direction, outward);
        auto built =
            sink_.Emit({position.x + out.x + up.x, position.y + out.y + up.y}, {1, -1}, color);
        if (built) {
            built =
                sink_.Emit({position.x + out.x - up.x, position.y + out.y - up.y}, {-1, -1}, color);
        }

        if (built) {
            built = sink_.Emit({position.x + in.x + up.x, position.y + in.y + up.y}, {1, 0}, color);
        }

        if (built) {
            built =
                sink_.Emit({position.x + in.x - up.x, position.y + in.y - up.y}, {-1, 0}, color);
        }

        if (!built) {
            return built;
        }

        return sink_.Quad();
    }

    // 선분 끝 몸통 사각형과 끝 캡이다.
    Result<void> EndCap(Vec2 position, Vec2 direction, float length, Vec2 up,
                        LinearColor color) noexcept {
        if (length <= LineSmallNumber) {
            return Result<void>::Success();
        }

        const float inward = math::Min(localFilterRadius_, length * 0.5f);
        const float outward = inward - localCapLength_;
        const Vec2 in = Scaled(direction, -inward);
        const Vec2 out = Scaled(direction, outward);
        auto built =
            sink_.Emit({position.x + in.x + up.x, position.y + in.y + up.y}, {1, 0}, color);
        if (built) {
            built =
                sink_.Emit({position.x + in.x - up.x, position.y + in.y - up.y}, {-1, 0}, color);
        }

        if (built) {
            built = sink_.Quad();
        }

        if (built) {
            built =
                sink_.Emit({position.x + out.x + up.x, position.y + out.y + up.y}, {1, 1}, color);
        }

        if (built) {
            built =
                sink_.Emit({position.x + out.x - up.x, position.y + out.y - up.y}, {-1, 1}, color);
        }

        if (!built) {
            return built;
        }

        return sink_.Quad();
    }

    GeometrySink& sink_;
    float localHalfThickness_;
    float localFilterRadius_;
    float localCapLength_;
};

// 선분이 축 정렬인지다(가로 또는 세로). 길이 0 선분은 방향이 없어 축 정렬이 아니다.
bool IsAxisAligned(Vec2 delta) noexcept {
    const bool degenerate =
        math::Abs(delta.x) < LineAxisTolerance && math::Abs(delta.y) < LineAxisTolerance;
    return !degenerate &&
           (math::Abs(delta.x) < LineAxisTolerance || math::Abs(delta.y) < LineAxisTolerance);
}

// 두 축 정렬 선분이 서로 수직인지다(가로 다음 세로, 세로 다음 가로).
bool IsPerpendicularAxisJoint(Vec2 before, Vec2 after) noexcept {
    return IsAxisAligned(before) && IsAxisAligned(after) &&
           (math::Abs(before.y) < LineAxisTolerance) != (math::Abs(after.y) < LineAxisTolerance);
}

// 안티에일리어싱 없는 선: 선분마다 사각형이다(UE 두께 ≠ 1 경로 — 두께 1의 LineList 대신).
// squareJoins면 축 정렬 선분이 수직으로 꺾이는 안쪽 점에서 두 선분을 길이 방향으로 반 두께씩
// 민다: 들어오는 선분은 모서리 픽셀을 끝까지 덮고, 나가는 선분은 그 픽셀 바깥 경계에서 시작한다.
// 픽셀 맞춤 점(픽셀 가운데)에서 모서리 픽셀을 한 번만, 래스터 규칙에 기대지 않고 덮는다.
Result<void> BuildSolidLine(GeometrySink& sink, Span<const Vec2> points,
                            Span<const LinearColor> colors, float thickness,
                            bool squareJoins = false) noexcept {
    const float half = thickness * 0.5f;
    for (usize i = 0; i + 1 < points.Size(); ++i) {
        Vec2 direction;
        float length = 0;
        const Vec2 delta{points[i + 1].x - points[i].x, points[i + 1].y - points[i].y};
        DirectionAndLength(delta, direction, length);
        if (length <= LineSmallNumber || half <= 0) {
            continue;
        }

        const Vec2 up{-direction.y * half, direction.x * half};
        const Vec2 shift{direction.x * half, direction.y * half};
        Vec2 a = points[i];
        Vec2 b = points[i + 1];
        if (squareJoins && i > 0 && IsPerpendicularAxisJoint(points[i] - points[i - 1], delta)) {
            a = a + shift;
        }

        if (squareJoins && i + 2 < points.Size() &&
            IsPerpendicularAxisJoint(delta, points[i + 2] - points[i + 1])) {
            b = b + shift;
        }
        auto built = sink.Emit({a.x + up.x, a.y + up.y}, {}, colors[i]);
        if (built) {
            built = sink.Emit({a.x - up.x, a.y - up.y}, {}, colors[i]);
        }

        if (built) {
            built = sink.Emit({b.x + up.x, b.y + up.y}, {}, colors[i + 1]);
        }

        if (built) {
            built = sink.Emit({b.x - up.x, b.y - up.y}, {}, colors[i + 1]);
        }

        if (built) {
            built = sink.Quad();
        }

        if (!built) {
            return built;
        }
    }

    return Result<void>::Success();
}

// 실선 조각 하나(점·색)를 만든다.
Result<void> BuildPiece(GeometrySink& sink, const PaintBox& box, float scale,
                        Span<const Vec2> points, Span<const LinearColor> colors) noexcept {
    if (points.Size() < 2) {
        return Result<void>::Success();
    }

    if (!box.lineAntialias) {
        return BuildSolidLine(sink, points, colors, box.lineThickness);
    }

    AntialiasedLine line(sink, box.lineThickness, scale);
    return line.Build(points, colors);
}

} // namespace

float LineTransformScale(const AffineTransform2D& transform) noexcept {
    const float determinant = transform.m00 * transform.m11 - transform.m01 * transform.m10;
    return math::Sqrt(math::Abs(determinant));
}

float LineInsideFilterU(float thickness, float scale) noexcept {
    const float half = thickness * scale * 0.5f;
    return (half - LineFilterRadius) / (half + LineFilterRadius);
}

Result<void> AppendLineGeometry(const PaintBox& box, Span<const PaintPoint> points,
                                Array<DrawVertex>& vertices, Array<uint32>& indices) noexcept {
    const float scale = LineTransformScale(box.geometry.render);
    if (!math::IsFinite(scale) || scale <= 0 || points.Size() < 2) {
        return Result<void>::Success();
    }

    // 점 위치·색(점 색 × 기록 tint)을 펼친다.
    Allocator& allocator = vertices.GetAllocator();
    Array<Vec2> positions(allocator);
    Array<LinearColor> colors(allocator);
    auto reserved = positions.TryReserve(points.Size());
    if (reserved) {
        reserved = colors.TryReserve(points.Size());
    }

    if (!reserved) {
        return reserved;
    }

    for (const PaintPoint& point : points) {
        (void)positions.TryPushBack(point.position);
        (void)colors.TryPushBack(point.color * box.color);
    }

    // 픽셀 맞춤 선(비AA 실선 — Docs/Design/UiToolkit 52.2절 3)은 UE LineList처럼 중심선 점을 창
    // 픽셀에 맞춘 뒤 창 좌표에서 넓힌다. 사각형 꼭짓점을 따로 맞추면 얇은 대각선 조각이 폭 0으로
    // 접힐 수 있다. 폭은 두께 × 배율을 반올림한 정수 픽셀(최소 1)이다. 홀수 폭은 중심을 픽셀
    // 가운데에, 짝수 폭은 픽셀 경계에 두어 축 정렬 선의 가장자리가 늘 정수에 온다(배율이 1보다
    // 작아도 선이 사라지지 않고, 1과 2 사이에서 두 배가 되지 않는다).
    if (box.pixelSnap && !box.lineAntialias && box.dashLength < LineMinDashLength) {
        const float pixels =
            math::Max(LineMinSnappedPixels, math::Floor(box.lineThickness * scale + 0.5f));
        const bool odd = (static_cast<int32>(pixels) & 1) != 0;
        const float center = odd ? LinePixelCenter : 0.0f;
        for (Vec2& position : positions) {
            position = box.geometry.render.Apply(position);
        }

        const auto snapCenter = [center](Vec2 position) noexcept {
            return Vec2(math::Floor(position.x + 0.5f - center) + center,
                        math::Floor(position.y + 0.5f - center) + center);
        };

        // 중심 규칙으로 맞춰 같은 자리에 겹치는 연속 점은 하나로 줄인다(맞추기 전 값과 색은 첫 점
        // 것). 길이 0 선분이 남으면 정사각 이음 판정에서 영 벡터가 가로로 보여 모서리를 두 번
        // 칠하거나 비운다. 끝점 규칙은 줄인 뒤 남은 처음·끝 선분으로 정한다(접혀 지워진 짧은 끝
        // 선분이 정하지 않게).
        const usize count = positions.Size();
        usize kept = count == 0 ? 0 : 1;
        Vec2 lastSnapped = count == 0 ? Vec2{} : snapCenter(positions[0]);
        for (usize i = 1; i < count; ++i) {
            const Vec2 snapped = snapCenter(positions[i]);
            if (snapped.x != lastSnapped.x || snapped.y != lastSnapped.y) {
                positions[kept] = positions[i];
                colors[kept] = colors[i];
                lastSnapped = snapped;
                ++kept;
            }
        }

        // 꺾은선 끝에서 접힌 묶음은 마지막 원래 점을 남긴다 — 끝 경계 규칙(Floor(x + 0.5))은 같은
        // 가운데 픽셀이라도 원래 좌표에 따라 1 px 달라진다. 끝 묶음의 마지막 점(count − 1)은 앞으로
        // 옮겨 쓴 자리보다 뒤라 덮이지 않았다.
        if (kept > 1) {
            positions[kept - 1] = positions[count - 1];
        }

        (void)positions.TryResize(kept); // 줄이기는 실패하지 않는다.
        (void)colors.TryResize(kept);

        // 축 정렬 선분의 끝점(꺾은선 처음·끝)은 길이 방향 좌표를 픽셀 경계에 맞춘다 — 끝이 픽셀
        // 가운데에 걸려 래스터 규칙에 기대지 않게(가로선이면 x, 세로선이면 y). 안쪽 점은 두 축 모두
        // 중심 규칙이고, 수직으로 꺾이면 BuildSolidLine의 정사각 이음이 모서리를 덮는다. 끝점을
        // 경계로 옮겨도 이웃 점과 겹치지 않는다(중심 규칙으로 한 픽셀 이상 떨어진 점이다).
        bool alongX[2] = {};
        bool alongY[2] = {};
        if (kept >= 2) {
            const Vec2 ends[2][2] = {{positions[0], positions[1]},
                                     {positions[kept - 1], positions[kept - 2]}};
            for (usize end = 0; end < 2; ++end) {
                const Vec2 delta = snapCenter(ends[end][1]) - snapCenter(ends[end][0]);
                alongX[end] = math::Abs(delta.y) < LineAxisTolerance;
                alongY[end] = math::Abs(delta.x) < LineAxisTolerance;
            }
        }

        for (usize i = 0; i < kept; ++i) {
            const usize end = i == 0 ? 0 : 1;
            const bool isEnd = i == 0 || i + 1 == kept;
            const float centerX = isEnd && alongX[end] ? 0.0f : center;
            const float centerY = isEnd && alongY[end] ? 0.0f : center;
            positions[i] = {math::Floor(positions[i].x + 0.5f - centerX) + centerX,
                            math::Floor(positions[i].y + 0.5f - centerY) + centerY};
        }

        // GeometrySink는 변환을 참조로 들므로 이름 있는 항등 변환을 넘긴다.
        const AffineTransform2D identity{};
        GeometrySink windowSink(identity, vertices, indices);
        return BuildSolidLine(windowSink, positions.View(), colors.View(), pixels, true);
    }

    GeometrySink sink(box.geometry.render, vertices, indices);
    if (box.dashLength < LineMinDashLength) {
        return BuildPiece(sink, box, scale, positions.View(), colors.View());
    }

    // 점선: 길이를 따라 걸으며 켜진 구간의 점을 모아 조각마다 만든다. 대시와 틈은 같은 길이이고
    // 거리 dashOffset에서 켜짐으로 시작한다(UE ModulateDashedLine과 같은 위상).
    const float dash = box.dashLength;
    Array<Vec2> piece(allocator);
    Array<LinearColor> pieceColors(allocator);
    const auto flush = [&]() noexcept {
        auto made = BuildPiece(sink, box, scale, piece.View(), pieceColors.View());
        piece.Clear();
        pieceColors.Clear();
        return made;
    };
    // 걷기는 double 누적 거리와 정수 대시 번호로 한다: 경계에 닿으면 위치에 경계 값을 그대로
    // 대입하고 번호를 하나 올린다(작은 step을 더하는 방식은 float 반올림으로 제자리에 멈출 수
    // 있다). 짝수 번호 대시가 켜짐이다.
    const auto dashLength = static_cast<double>(dash);
    double segmentStart = static_cast<double>(box.dashOffset);
    auto dashIndex = static_cast<int64>(math::Floor(segmentStart / dashLength));
    for (usize i = 0; i + 1 < positions.Size(); ++i) {
        const Vec2 a = positions[i];
        const Vec2 b = positions[i + 1];
        Vec2 direction;
        float length = 0;
        DirectionAndLength({b.x - a.x, b.y - a.y}, direction, length);
        const double segmentEnd = segmentStart + static_cast<double>(length);
        double cursor = segmentStart;
        while (cursor < segmentEnd) {
            const double boundary = static_cast<double>(dashIndex + 1) * dashLength;
            const double stop = boundary < segmentEnd ? boundary : segmentEnd;
            const bool on = (dashIndex % 2) == 0;
            if (on && stop > cursor) {
                const auto t0 = static_cast<float>(cursor - segmentStart);
                const auto t1 = static_cast<float>(stop - segmentStart);
                Result<void> added = Result<void>::Success();
                if (piece.IsEmpty()) {
                    added = piece.TryPushBack({a.x + direction.x * t0, a.y + direction.y * t0});
                    if (added) {
                        added =
                            pieceColors.TryPushBack(Lerp(colors[i], colors[i + 1], t0 / length));
                    }
                }

                if (added) {
                    added = piece.TryPushBack({a.x + direction.x * t1, a.y + direction.y * t1});
                }

                if (added) {
                    added = pieceColors.TryPushBack(Lerp(colors[i], colors[i + 1], t1 / length));
                }

                if (!added) {
                    return added;
                }
            } else if (!on && !piece.IsEmpty()) {
                auto made = flush();
                if (!made) {
                    return made;
                }
            }

            if (boundary >= segmentEnd) {
                break;
            }

            cursor = boundary;
            ++dashIndex;
        }

        segmentStart = segmentEnd;
    }

    return flush();
}

Result<void> AppendMeshGeometry(const PaintBox& box, Span<const PaintPoint> points,
                                Array<DrawVertex>& vertices, Array<uint32>& indices) noexcept {
    GeometrySink sink(box.geometry.render, vertices, indices);
    // 머티리얼이 읽는 요소의 픽셀 크기다. 삼각형에는 상자가 없으므로 모든 점을 감싼 상자로 한다.
    Vec2 pixelSize{};
    if (!box.material.IsNull() && !points.IsEmpty()) {
        Vec2 low = points[0].position;
        Vec2 high = low;
        for (const PaintPoint& point : points) {
            low = {math::Min(low.x, point.position.x), math::Min(low.y, point.position.y)};
            high = {math::Max(high.x, point.position.x), math::Max(high.y, point.position.y)};
        }

        const AffineTransform2D& render = box.geometry.render;
        pixelSize = {
            (high.x - low.x) * math::Sqrt(render.m00 * render.m00 + render.m10 * render.m10),
            (high.y - low.y) * math::Sqrt(render.m01 * render.m01 + render.m11 * render.m11)};
    }

    for (const PaintPoint& point : points) {
        const uint32 index = sink.VertexCount();
        auto built = sink.Emit(point.position, point.uv, point.color * box.color,
                               {point.uv.x, point.uv.y, pixelSize.x, pixelSize.y});
        if (built) {
            built = sink.Index(index);
        }

        if (!built) {
            return built;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui::detail
