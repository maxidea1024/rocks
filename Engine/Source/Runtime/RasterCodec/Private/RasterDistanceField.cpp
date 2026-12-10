#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RasterCodec/RasterDistanceField.h>

namespace rocks::raster {

namespace {

// 경계 덮임이다. 이보다 많이 덮인 화소의 중심은 안쪽이다.
constexpr float DistanceFieldEdgeCoverage = 0.5f;

// 화소 중심에서 화소 변까지다(화소 한 변 = 1).
constexpr float DistanceFieldHalfPixel = 0.5f;

// 덮임 기울기가 이보다 짧으면 방향이 없다고 보고 경계 조각을 점으로 둔다.
constexpr float DistanceFieldMinGradient = 1e-6f;

// 부분 덮임 화소가 품는 경계 조각의 반길이다(화소). 조각이 짧으면 굽은 경계 가까이 두 조각 사이에
// 낀 화소가 멀게 재지고(점만 두면 원 경계 바로 밖에서 0.3 화소), 길면 바깥 모서리 너머로 조각이
// 뻗어 가깝게 재진다. 0.5가 두 오차의 균형이다(43.8절 2 측정).
constexpr float DistanceFieldSegmentHalfLength = 0.5f;

// 작업 버퍼 allocator다. 쓰는 쪽에 allocator 인자를 넘기게 하지 않는다(모듈 기본 allocator).
// 호출 동안만 잡고 돌려주므로 정적 소멸 때 남은 할당이 없다.
Allocator& DistanceFieldScratchAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

struct CoverageGrid {
    Span<const float> coverage;
    int64 width = 0;
    int64 height = 0;

    // 격자 밖은 덮임 0이다(꽉 찬 격자는 격자 사각형 모양).
    float At(int64 x, int64 y) const noexcept {
        if (x < 0 || y < 0 || x >= width || y >= height) {
            return 0.0f;
        }

        return math::Clamp(coverage[static_cast<usize>(y * width + x)], 0.0f, 1.0f);
    }
};

bool IsBinary(float a) noexcept {
    return a <= 0.0f || a >= 1.0f;
}

bool IsInside(float a) noexcept {
    return a > DistanceFieldEdgeCoverage;
}

// 경계 조각이다: point를 지나고 normal에 수직인 길이 2 × 반길이 선분. normal이 0이면 점이다.
struct EdgeSegment {
    float pointX = 0.0f;
    float pointY = 0.0f;
    float normalX = 0.0f;
    float normalY = 0.0f;
};

// 화소 중심 (x, y)에서 조각까지의 거리다.
float SegmentDistance(const EdgeSegment& segment, float x, float y) noexcept {
    const float rx = x - segment.pointX;
    const float ry = y - segment.pointY;
    if (segment.normalX == 0.0f && segment.normalY == 0.0f) {
        return math::Sqrt(rx * rx + ry * ry);
    }

    const float across = rx * segment.normalX + ry * segment.normalY;
    const float along = math::Abs(ry * segment.normalX - rx * segment.normalY);
    const float beyond = math::Max(along - DistanceFieldSegmentHalfLength, 0.0f);
    return math::Sqrt(across * across + beyond * beyond);
}

// 부분 덮임 a인 화소의 중심에서 곧은 경계까지 안쪽(n 방향) 거리다. 바깥 중심이면 음수다. 경계가
// 법선 (nx, ny)로 화소를 자를 때의 덮임-거리 관계를 거꾸로 푼다(Gustavson·Strand 2011 "Anti-aliased
// Euclidean distance transform"의 edgedf) — 축 방향은 a − 0.5, 대각은 모서리 삼각형 몫을 따진다.
float CoverageInset(float a, float nx, float ny) noexcept {
    float major = math::Abs(nx);
    float minor = math::Abs(ny);
    if (major < minor) {
        const float swapped = major;
        major = minor;
        minor = swapped;
    }

    if (minor <= 0.0f) {
        return a - DistanceFieldEdgeCoverage;
    }

    // 경계가 화소 모서리 삼각형만 자르는 덮임 한도다.
    const float cornerCoverage = DistanceFieldHalfPixel * minor / major;
    float outward = 0.0f;
    if (a < cornerCoverage) {
        outward = DistanceFieldHalfPixel * (major + minor) - math::Sqrt(2.0f * major * minor * a);
    } else if (a < 1.0f - cornerCoverage) {
        outward = (DistanceFieldEdgeCoverage - a) * major;
    } else {
        outward = -DistanceFieldHalfPixel * (major + minor) +
                  math::Sqrt(2.0f * major * minor * (1.0f - a));
    }

    return -outward;
}

// 화소 (x, y)의 경계 조각을 seed에 넣는다. 경계를 품지 않으면 false다. 부분 덮임 화소는 늘
// 품는다. 0·1 화소는 반대쪽 0·1 이웃(4 방향)과 맞닿을 때만 품고, 그 조각은 맞닿은 화소 변이다 —
// 부분 덮임 이웃이 있으면 경계는 그 이웃 안에 있다.
bool TrySeed(const CoverageGrid& grid, int64 x, int64 y, EdgeSegment& seed) noexcept {
    const float a = grid.At(x, y);
    const float cx = static_cast<float>(x);
    const float cy = static_cast<float>(y);
    if (IsBinary(a)) {
        constexpr int64 offsets[][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
        for (const auto& offset : offsets) {
            const float b = grid.At(x + offset[0], y + offset[1]);
            if (IsBinary(b) && IsInside(b) != IsInside(a)) {
                const float ox = static_cast<float>(offset[0]);
                const float oy = static_cast<float>(offset[1]);
                seed = {cx + DistanceFieldHalfPixel * ox, cy + DistanceFieldHalfPixel * oy, ox, oy};
                return true;
            }
        }

        return false;
    }

    // 덮임이 커지는 방향(Sobel 기울기, 안쪽)이 법선이다.
    const float gx = (grid.At(x + 1, y - 1) + 2.0f * grid.At(x + 1, y) + grid.At(x + 1, y + 1)) -
                     (grid.At(x - 1, y - 1) + 2.0f * grid.At(x - 1, y) + grid.At(x - 1, y + 1));
    const float gy = (grid.At(x - 1, y + 1) + 2.0f * grid.At(x, y + 1) + grid.At(x + 1, y + 1)) -
                     (grid.At(x - 1, y - 1) + 2.0f * grid.At(x, y - 1) + grid.At(x + 1, y - 1));
    const float length = math::Sqrt(gx * gx + gy * gy);
    float nx = 0.0f;
    float ny = 0.0f;
    if (length > DistanceFieldMinGradient) {
        nx = gx / length;
        ny = gy / length;
    }

    const float inset = CoverageInset(a, nx, ny);
    seed = {cx - nx * inset, cy - ny * inset, nx, ny};
    return true;
}

// 화소 (x, y)가 이웃 (nx, ny)의 조각을 받으면 더 가까운지 보고 바꾼다.
void Offer(Span<EdgeSegment> segments, Span<float> distances, int64 width, int64 height, int64 x,
           int64 y, int64 nx, int64 ny) noexcept {
    if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
        return;
    }

    const usize neighbor = static_cast<usize>(ny * width + nx);
    if (distances[neighbor] >= DistanceFieldUnreached) {
        return;
    }

    const usize self = static_cast<usize>(y * width + x);
    const float distance =
        SegmentDistance(segments[neighbor], static_cast<float>(x), static_cast<float>(y));
    if (distance < distances[self]) {
        distances[self] = distance;
        segments[self] = segments[neighbor];
    }
}

} // namespace

Result<void> BuildSignedDistanceField(Span<const float> coverage, uint32 width, uint32 height,
                                      Span<float> distances) noexcept {
    if (width == 0 || height == 0 || width > MaxDistanceFieldDimension ||
        height > MaxDistanceFieldDimension) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = usize{width} * height;
    if (coverage.Size() != count || distances.Size() != count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < count; ++index) {
        if (!math::IsFinite(coverage[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 화소마다 가장 가까운 경계 조각이다. 거리(distances 칸)가 DistanceFieldUnreached면 아직 없다.
    Array<EdgeSegment> scratch(DistanceFieldScratchAllocator());
    if (!scratch.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const Span<EdgeSegment> segments = scratch.View();
    const CoverageGrid grid{coverage, int64{width}, int64{height}};
    const int64 w = grid.width;
    const int64 h = grid.height;
    for (int64 y = 0; y < h; ++y) {
        for (int64 x = 0; x < w; ++x) {
            const usize index = static_cast<usize>(y * w + x);
            distances[index] = DistanceFieldUnreached;
            if (TrySeed(grid, x, y, segments[index])) {
                distances[index] =
                    SegmentDistance(segments[index], static_cast<float>(x), static_cast<float>(y));
            }
        }
    }

    // 조각을 8 이웃으로 두 번 훑어 퍼뜨린다(8SSEDT 순서의 dead reckoning — 받은 조각까지의 실제
    // 거리를 다시 잰다).
    for (int64 y = 0; y < h; ++y) {
        for (int64 x = 0; x < w; ++x) {
            Offer(segments, distances, w, h, x, y, x - 1, y);
            Offer(segments, distances, w, h, x, y, x - 1, y - 1);
            Offer(segments, distances, w, h, x, y, x, y - 1);
            Offer(segments, distances, w, h, x, y, x + 1, y - 1);
        }

        for (int64 x = w - 1; x >= 0; --x) {
            Offer(segments, distances, w, h, x, y, x + 1, y);
        }
    }

    for (int64 y = h - 1; y >= 0; --y) {
        for (int64 x = w - 1; x >= 0; --x) {
            Offer(segments, distances, w, h, x, y, x + 1, y);
            Offer(segments, distances, w, h, x, y, x + 1, y + 1);
            Offer(segments, distances, w, h, x, y, x, y + 1);
            Offer(segments, distances, w, h, x, y, x - 1, y + 1);
        }

        for (int64 x = 0; x < w; ++x) {
            Offer(segments, distances, w, h, x, y, x - 1, y);
        }
    }

    // 안쪽은 음수다. 경계가 없는 격자(모두 0)는 DistanceFieldUnreached 그대로(바깥)다.
    for (int64 y = 0; y < h; ++y) {
        for (int64 x = 0; x < w; ++x) {
            const usize index = static_cast<usize>(y * w + x);
            if (IsInside(grid.At(x, y))) {
                distances[index] = -distances[index];
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::raster
