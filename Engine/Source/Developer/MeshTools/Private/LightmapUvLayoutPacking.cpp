#include "LightmapAllocator2D.h"
#include "LightmapUvChart.h"

#include "LightmapIntroSort.h"

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Atomics.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Task/ParallelFor.h>

// 라이트맵 UV 배치다(Docs/Design/Ignis 5.3절 4·5, 14.7.1절, UE FChartPacker·CommitPackedUVs —
// LayoutUV.cpp 판 10). 식·연산 순서·정렬(UE IntroSort)을 UE와 같게 둔다.
namespace rocks::mesh_build {

namespace {

// 가장자리 여백 texel 수다(설정 값에서 뺀다 — UE ForceLightmapPadding).
constexpr uint32 LightmapPaddingTexels = 2;

// 설정 해상도 범위다(14.7.2절 — 2048은 28.4 고정 소수 래스터의 상한).
constexpr uint32 MinLayoutResolutionSetting = 3;
constexpr uint32 MaxLayoutResolutionSetting = 2048;

// 배율 탐색 값이다(UE LinearSearchStart·LinearSearchStep·BinarySearchSteps).
constexpr float LinearSearchStart = 0.5f;
constexpr float LinearSearchStep = 0.5f;
constexpr uint32 BinarySearchSteps = 6;

// 이분 탐색 조기 종료다(효율 변화가 1퍼센트 포인트 이하 — UE Segments2D).
constexpr float EfficiencyPercent = 100.0f;
constexpr float EfficiencyEarlyOutPercent = 1.0f;

// chart 크기 재조정 반복이다(UE ScaleCharts).
constexpr uint32 ScaleIterations = 1000;
constexpr float ChartEdgeEpsilon = 0.01f;
constexpr float RebalanceStop = 1.01f;

// 방향 수다(회전 넷 × 뒤집기 — UE OrientChart).
constexpr int32 Orientations = 8;

// 래스터 고정 소수와 팽창이다(28.4, 1 texel — UE RasterizeTriangle<16>).
constexpr float FixedPointScale = 16.0f;
constexpr int64 FixedPointOne = 16;
constexpr int64 RasterDilate = 16;

// 고정 소수 변환의 반올림 값이다(UE (int32)(16x + 0.5)).
constexpr float FixedPointRound = 0.5f;

// chart를 칠할 때 꼭짓점을 texel 중심으로 옮기는 값이다(UE OrientChart의 + 0.5).
constexpr float TexelCenter = 0.5f;

// 고정 소수 변환에서 자르는 범위다(2^30 — 2048 이하 해상도에서는 닿지 않고, 변 식의 int64 곱이
// 넘치지 않는다).
constexpr float FixedPointLimit = 1073741824.0f;

// 최선 rect 초기값이다(UE {~0u, ~0u, ~0u, ~0u} — 합이 uint32로 감긴다).
constexpr uint32 NoRect = NumericLimits<uint32>::Max();

// 아직 고른 방향이 없음 표지다.
constexpr int32 NoOrientation = -1;

// 래스터 해시 → 찾은 자리다(UE BestStartPos — 같은 래스터는 지난번 자리부터 찾는다).
struct StartPosition {
    uint32 x = 0;
    uint32 y = 0;
};

// BLAKE3 출력은 고르게 퍼져 있으므로 앞 8 byte를 그대로 테이블 해시로 쓴다.
struct RasterHashKey {
    uint64 operator()(const ContentHash& hash) const noexcept {
        uint64 value = 0;
        platform::MemoryCopy(&value, hash.bytes, sizeof(value));
        return value;
    }
};

using StartPositions = HashMap<ContentHash, StartPosition, RasterHashKey>;

// 배치 중단 판정이다. 이미 확인된 성공(더 큰 배율)보다 뒤인 후보만 중단한다.
struct AbortCheck {
    const uint32* firstSuccess = nullptr;
    uint32 candidate = 0;

    bool Aborted() const noexcept {
        return firstSuccess != nullptr &&
               platform::AtomicLoad<platform::MemoryOrder::Relaxed>(firstSuccess) < candidate;
    }
};

struct Packer {
    const LightmapCharts& found;
    uint32 resolution = 0;
    float totalUvArea = 0.0f;
};

Vec2 PackUv(const Vec2& uv, const LightmapChart& chart) noexcept {
    return Vec2(uv.x * chart.packingScaleU.x + uv.y * chart.packingScaleV.x + chart.packingBias.x,
                uv.x * chart.packingScaleU.y + uv.y * chart.packingScaleV.y + chart.packingBias.y);
}

// UE ScaleCharts다(판 3 이상 — Id 순으로 되돌린 뒤 균일·축별 재조정, 그다음 면적 큰 순).
void ScaleCharts(const Packer& packer, Span<LightmapChart> charts, float uvScale) noexcept {
    for (LightmapChart& chart : charts) {
        chart.uvScale = Vec2(chart.worldScale.x * uvScale, chart.worldScale.y * uvScale);
    }

    UeIntroSort(charts, [](const LightmapChart& a, const LightmapChart& b) noexcept {
        return a.id < b.id;
    });

    const float maxChartEdge = static_cast<float>(packer.resolution) - 1.0f;

    // 균일 재조정: 넘치는 chart를 최대 크기로 줄이고 나머지를 키워 전체 면적을 맞춘다. 배율은
    // 반복마다 누적된다(UE와 같다).
    float uniformScale = 1.0f;
    for (uint32 iteration = 0; iteration < ScaleIterations; ++iteration) {
        uint32 maxedOut = 0;
        float scaledUvArea = 0.0f;
        for (LightmapChart& chart : charts) {
            const Vec2 size(chart.maxUv.x - chart.minUv.x, chart.maxUv.y - chart.minUv.y);
            const Vec2 scaled(size.x * chart.uvScale.x * uniformScale,
                              size.y * chart.uvScale.y * uniformScale);
            const float longest = math::Max(scaled.x, scaled.y);
            if (longest + ChartEdgeEpsilon > maxChartEdge) {
                chart.uvScale.x = maxChartEdge / math::Max(size.x, size.y);
                chart.uvScale.y = maxChartEdge / math::Max(size.x, size.y);
                ++maxedOut;
            } else {
                chart.uvScale.x *= uniformScale;
                chart.uvScale.y *= uniformScale;
            }

            scaledUvArea += chart.uvArea * chart.uvScale.x * chart.uvScale.y;
        }

        if (maxedOut == 0 || maxedOut == charts.Size()) {
            break;
        }

        const float rebalance = uvScale * math::Sqrt(packer.totalUvArea / scaledUvArea);
        if (rebalance < RebalanceStop) {
            break;
        }

        uniformScale = rebalance;
    }

    // 축별 재조정.
    float nonuniformScale = 1.0f;
    for (uint32 iteration = 0; iteration < ScaleIterations; ++iteration) {
        uint32 maxedOut = 0;
        float scaledUvArea = 0.0f;
        for (LightmapChart& chart : charts) {
            for (uint32 axis = 0; axis < 2; ++axis) {
                const float size =
                    AxisComponent(chart.maxUv, axis) - AxisComponent(chart.minUv, axis);
                const float scaled = size * AxisComponent(chart.uvScale, axis) * nonuniformScale;
                if (scaled + ChartEdgeEpsilon > maxChartEdge) {
                    AxisComponent(chart.uvScale, axis) = maxChartEdge / size;
                    ++maxedOut;
                } else {
                    AxisComponent(chart.uvScale, axis) *= nonuniformScale;
                }
            }

            scaledUvArea += chart.uvArea * chart.uvScale.x * chart.uvScale.y;
        }

        if (maxedOut == 0 || maxedOut == charts.Size() * 2) {
            break;
        }

        const float rebalance = uvScale * math::Sqrt(packer.totalUvArea / scaledUvArea);
        if (rebalance < RebalanceStop) {
            break;
        }

        nonuniformScale = rebalance;
    }

    // 큰 rect부터 놓는다(UE IntroSort — 같은 면적의 순서도 UE와 같다).
    UeIntroSort(charts, [](const LightmapChart& a, const LightmapChart& b) noexcept {
        const float areaA =
            ((a.maxUv.x - a.minUv.x) * a.uvScale.x) * ((a.maxUv.y - a.minUv.y) * a.uvScale.y);
        const float areaB =
            ((b.maxUv.x - b.minUv.x) * b.uvScale.x) * ((b.maxUv.y - b.minUv.y) * b.uvScale.y);
        return areaA > areaB;
    });
}

// UE OrientChart다(0·90·180·270도 회전과 x 뒤집기).
void OrientChart(LightmapChart& chart, int32 orientation) noexcept {
    const Vec2 scale = chart.uvScale;
    float biasU = 0.0f;
    float biasV = 0.0f;
    switch (orientation) {
    case 0:
        chart.packingScaleU = Vec2(scale.x, 0.0f);
        chart.packingScaleV = Vec2(0.0f, scale.y);
        biasU = chart.minUv.x;
        biasV = chart.minUv.y;
        break;
    case 1:
        chart.packingScaleU = Vec2(-scale.x, 0.0f);
        chart.packingScaleV = Vec2(0.0f, scale.y);
        biasU = chart.maxUv.x;
        biasV = chart.minUv.y;
        break;
    case 2:
        chart.packingScaleU = Vec2(0.0f, -scale.x);
        chart.packingScaleV = Vec2(scale.y, 0.0f);
        biasU = chart.maxUv.x;
        biasV = chart.minUv.y;
        break;
    case 3:
        chart.packingScaleU = Vec2(0.0f, scale.x);
        chart.packingScaleV = Vec2(scale.y, 0.0f);
        biasU = chart.minUv.x;
        biasV = chart.minUv.y;
        break;
    case 4:
        chart.packingScaleU = Vec2(-scale.x, 0.0f);
        chart.packingScaleV = Vec2(0.0f, -scale.y);
        biasU = chart.maxUv.x;
        biasV = chart.maxUv.y;
        break;
    case 5:
        chart.packingScaleU = Vec2(scale.x, 0.0f);
        chart.packingScaleV = Vec2(0.0f, -scale.y);
        biasU = chart.minUv.x;
        biasV = chart.maxUv.y;
        break;
    case 6:
        chart.packingScaleU = Vec2(0.0f, scale.x);
        chart.packingScaleV = Vec2(-scale.y, 0.0f);
        biasU = chart.minUv.x;
        biasV = chart.maxUv.y;
        break;
    default:
        chart.packingScaleU = Vec2(0.0f, -scale.x);
        chart.packingScaleV = Vec2(-scale.y, 0.0f);
        biasU = chart.maxUv.x;
        biasV = chart.maxUv.y;
        break;
    }

    // UE: −biasU × PackingScaleU − biasV × PackingScaleV + 0.5.
    chart.packingBias =
        Vec2(-biasU * chart.packingScaleU.x - biasV * chart.packingScaleV.x + TexelCenter,
             -biasU * chart.packingScaleU.y - biasV * chart.packingScaleV.y + TexelCenter);
}

// float → 28.4 고정 소수다(UE (int32)(16x + 0.5) — 0 쪽으로 자른다). 범위 밖·NaN은 잘라 정의되지
// 않은 변환을 막는다.
int64 ToFixedPoint(float value) noexcept {
    const float scaled = FixedPointScale * value + FixedPointRound;
    if (!(scaled > -FixedPointLimit)) {
        return math::IsNaN(scaled) ? 0 : static_cast<int64>(-FixedPointLimit);
    }

    if (!(scaled < FixedPointLimit)) {
        return static_cast<int64>(FixedPointLimit);
    }

    return static_cast<int64>(scaled);
}

// UE RasterizeTriangle<16>이다(1 texel 팽창 — 정사각형과의 Minkowski 합). UE는 int32라 2048 초과
// 해상도에서 넘치지만 Rocks는 int64로 계산한다(2048 이하에서는 결과가 같다).
void RasterizeTriangle(LightmapAllocator2D& raster, const Vec2 (&points)[3], int64 scissorWidth,
                       int64 scissorHeight) noexcept {
    Vec2 p0(points[0].x - TexelCenter, points[0].y - TexelCenter);
    const Vec2 p1(points[1].x - TexelCenter, points[1].y - TexelCenter);
    Vec2 p2(points[2].x - TexelCenter, points[2].y - TexelCenter);

    // winding을 맞춘다.
    const float facing = (p0.x - p1.x) * (p2.y - p0.y) - (p0.y - p1.y) * (p2.x - p0.x);
    if (facing < 0.0f) {
        const Vec2 swapped = p0;
        p0 = p2;
        p2 = swapped;
    }

    const int64 x0 = ToFixedPoint(p0.x);
    const int64 x1 = ToFixedPoint(p1.x);
    const int64 x2 = ToFixedPoint(p2.x);
    const int64 y0 = ToFixedPoint(p0.y);
    const int64 y1 = ToFixedPoint(p1.y);
    const int64 y2 = ToFixedPoint(p2.y);

    // C++ 정수 나눗셈은 0 쪽으로 자른다(UE와 같은 식).
    int64 minX =
        (math::Min(x0, math::Min(x1, x2)) - RasterDilate + FixedPointOne - 1) / FixedPointOne;
    int64 maxX =
        (math::Max(x0, math::Max(x1, x2)) + RasterDilate + FixedPointOne - 1) / FixedPointOne;
    int64 minY =
        (math::Min(y0, math::Min(y1, y2)) - RasterDilate + FixedPointOne - 1) / FixedPointOne;
    int64 maxY =
        (math::Max(y0, math::Max(y1, y2)) + RasterDilate + FixedPointOne - 1) / FixedPointOne;
    minX = math::Clamp<int64>(minX, 0, scissorWidth);
    maxX = math::Clamp<int64>(maxX, 0, scissorWidth);
    minY = math::Clamp<int64>(minY, 0, scissorHeight);
    maxY = math::Clamp<int64>(maxY, 0, scissorHeight);

    const int64 dx01 = x0 - x1;
    const int64 dx12 = x1 - x2;
    const int64 dx20 = x2 - x0;
    const int64 dy01 = y0 - y1;
    const int64 dy12 = y1 - y2;
    const int64 dy20 = y2 - y0;

    // 반 변 상수와 채우기 규칙.
    int64 c0 = dy01 * x0 - dx01 * y0;
    int64 c1 = dy12 * x1 - dx12 * y1;
    int64 c2 = dy20 * x2 - dx20 * y2;
    c0 += (dy01 < 0 || (dy01 == 0 && dx01 > 0)) ? 0 : -1;
    c1 += (dy12 < 0 || (dy12 == 0 && dx12 > 0)) ? 0 : -1;
    c2 += (dy20 < 0 || (dy20 == 0 && dx20 > 0)) ? 0 : -1;

    // 변을 팽창한다.
    c0 += (math::Abs(dx01) + math::Abs(dy01)) * RasterDilate;
    c1 += (math::Abs(dx12) + math::Abs(dy12)) * RasterDilate;
    c2 += (math::Abs(dx20) + math::Abs(dy20)) * RasterDilate;
    for (int64 y = minY; y < maxY; ++y) {
        for (int64 x = minX; x < maxX; ++x) {
            // 세 변 값이 모두 0 이상이다.
            int64 inside = c0 + (dx01 * y - dy01 * x) * FixedPointOne;
            inside |= c1 + (dx12 * y - dy12 * x) * FixedPointOne;
            inside |= c2 + (dx20 * y - dy20 * x) * FixedPointOne;
            if (inside >= 0) {
                raster.SetBit(static_cast<uint32>(x), static_cast<uint32>(y));
            }
        }
    }
}

Result<void> RasterizeChart(const Packer& packer, const LightmapChart& chart, uint32 rectW,
                            uint32 rectH, LightmapAllocator2D& raster) noexcept {
    if (auto cleared = raster.Clear(); !cleared) {
        return cleared;
    }

    for (uint32 tri = chart.firstTri; tri < chart.lastTri; ++tri) {
        Vec2 points[3];
        for (uint32 k = 0; k < 3; ++k) {
            points[k] = PackUv(packer.found.texCoords[3 * packer.found.sortedTris[tri] + k], chart);
        }

        RasterizeTriangle(raster, points, rectW, rectH);
    }

    return raster.CreateUsedSegments();
}

// UE IsBestRect(OptimalSurfaceArea): 오른쪽 위 끝 좌표 합이 작을수록 좋다(uint32로 감긴다 — UE와
// 같다).
bool BetterRect(const void* context, const LightmapAllocator2D::Rect& rect) noexcept {
    const auto& best = *static_cast<const LightmapAllocator2D::Rect*>(context);
    return ((rect.x + rect.w) + (rect.y + rect.h)) < ((best.x + best.w) + (best.y + best.h));
}

// float 크기를 rect 한 변으로 바꾼다(UE CeilToInt(|size| + 1)을 해상도로 자른다).
uint32 RectSide(float size, uint32 resolution) noexcept {
    const float side = math::Ceil(math::Abs(size) + 1.0f);
    if (!(side < static_cast<float>(resolution))) {
        return resolution;
    }

    return static_cast<uint32>(static_cast<int32>(side));
}

struct PackRasters {
    explicit PackRasters(uint32 resolution, Allocator& allocator) noexcept
        : best(LightmapAllocator2D::Mode::UsedSegments, resolution, resolution, allocator),
          chart(LightmapAllocator2D::Mode::UsedSegments, resolution, resolution, allocator),
          layout(LightmapAllocator2D::Mode::FreeSegments, resolution, resolution, allocator),
          startPositions(allocator) {
    }

    LightmapAllocator2D best;
    LightmapAllocator2D chart;
    LightmapAllocator2D layout;
    StartPositions startPositions;
};

// chart 하나의 8방향 가운데 최선 자리를 찾는다. 찾으면 bestOrientation ≥ 0이다.
Result<void> FindChartPlace(const Packer& packer, LightmapChart& chart, PackRasters& rasters,
                            int32& bestOrientation, LightmapAllocator2D::Rect& bestRect) noexcept {
    bestOrientation = NoOrientation;
    bestRect = LightmapAllocator2D::Rect{NoRect, NoRect, NoRect, NoRect};
    const LightmapAllocator2D::BestRectTest better{BetterRect, &bestRect};
    for (int32 orientation = 0; orientation < Orientations; ++orientation) {
        OrientChart(chart, orientation);
        const Vec2 extent(chart.maxUv.x - chart.minUv.x, chart.maxUv.y - chart.minUv.y);
        const Vec2 size(extent.x * chart.packingScaleU.x + extent.y * chart.packingScaleV.x,
                        extent.x * chart.packingScaleU.y + extent.y * chart.packingScaleV.y);
        LightmapAllocator2D::Rect rect;
        rect.w = RectSide(size.x, packer.resolution);
        rect.h = RectSide(size.y, packer.resolution);

        // 1·5는 앞 방향의 x 뒤집기, 3·7은 앞 방향의 y 뒤집기와 래스터가 같다.
        Result<void> drawn = Result<void>::Success();
        if (orientation % 4 == 1) {
            drawn = rasters.chart.FlipX();
        } else if (orientation % 4 == 3) {
            drawn = rasters.chart.FlipY();
        } else {
            drawn = RasterizeChart(packer, chart, rect.w, rect.h, rasters.chart);
        }

        if (!drawn) {
            return drawn;
        }

        bool found = false;
        LightmapAllocator2D::Rect rasterRect = rect;
        rasterRect.w = rasters.chart.RasterWidth();
        rasterRect.h = rasters.chart.RasterHeight();

        // 칠한 것이 없으면 (0, 0)이다(UE와 같다 — 겹칠 수 있고 검사기가 IGN003으로 보고한다).
        if (rasterRect.w == 0 && rasterRect.h == 0) {
            rect.x = 0;
            rect.y = 0;
            found = true;
        } else {
            const ContentHash hash = rasters.chart.RasterHash();
            if (const StartPosition* start = rasters.startPositions.Find(hash)) {
                rasterRect.x = start->x;
                rasterRect.y = start->y;
            }

            found = rasters.layout.FindWithSegments(rasterRect, rasters.chart, better);
            if (found) {
                auto stored = rasters.startPositions.InsertOrAssign(
                    hash, StartPosition{rasterRect.x, rasterRect.y});
                if (!stored) {
                    return Result<void>::Failure(stored.Error());
                }

                // w·h는 rect 그대로 둔다(래스터 크기와 다를 수 있다 — UE와 같다).
                rect.x = rasterRect.x;
                rect.y = rasterRect.y;
            }
        }

        if (!found || !BetterRect(&bestRect, rect)) {
            continue;
        }

        if (auto copied = rasters.best.CopyFrom(rasters.chart); !copied) {
            return copied;
        }

        bestOrientation = orientation;
        bestRect = rect;

        // (0, 0)보다 좋은 자리는 없다.
        if (bestRect.x == 0 && bestRect.y == 0) {
            break;
        }
    }

    return Result<void>::Success();
}

// UE PackCharts다. 모든 chart를 놓으면 fit이다.
Result<void> PackCharts(const Packer& packer, Span<LightmapChart> charts, float uvScale,
                        Allocator& scratch, const AbortCheck& abort, float& efficiency,
                        bool& fit) noexcept {
    ScaleCharts(packer, charts, uvScale);
    fit = false;
    efficiency = 0.0f;
    PackRasters rasters(packer.resolution, scratch);
    LightmapAllocator2D* const allocators[] = {&rasters.best, &rasters.chart, &rasters.layout};
    for (LightmapAllocator2D* raster : allocators) {
        if (auto initialized = raster->Initialize(); !initialized) {
            return initialized;
        }
    }

    for (LightmapChart& chart : charts) {
        if (abort.Aborted()) {
            return Result<void>::Success();
        }

        int32 bestOrientation = NoOrientation;
        LightmapAllocator2D::Rect bestRect;
        if (auto placed = FindChartPlace(packer, chart, rasters, bestOrientation, bestRect);
            !placed) {
            return placed;
        }

        // 어느 방향으로도 안 들어간다.
        if (bestOrientation == NoOrientation) {
            return Result<void>::Success();
        }

        OrientChart(chart, bestOrientation);
        if (auto allocated = rasters.layout.Alloc(bestRect, rasters.best); !allocated) {
            return allocated;
        }

        chart.packingBias.x += static_cast<float>(bestRect.x);
        chart.packingBias.y += static_cast<float>(bestRect.y);
    }

    if (abort.Aborted()) {
        return Result<void>::Success();
    }

    const uint32 totalTexels = packer.resolution * packer.resolution;
    efficiency = static_cast<float>(rasters.layout.UsedTexels()) / static_cast<float>(totalTexels);
    fit = true;
    return Result<void>::Success();
}

// 선형 탐색의 후보 하나다(병렬이면 worker가 맡는다).
struct Candidate {
    explicit Candidate(Allocator& allocator) noexcept : charts(allocator) {
    }

    Array<LightmapChart> charts;
    float scale = 0.0f;
    float efficiency = 0.0f;
    bool fit = false;
    Result<void> status = Result<void>::Success();
};

struct CandidateJob {
    const Packer* packer = nullptr;
    Candidate* candidate = nullptr;
    Allocator* scratch = nullptr;
    AbortCheck abort;
};

// 후보 하나를 결정적 부동소수점 환경에서 배치하고, 성공하면 확인된 성공 번호를 줄인다.
void RunCandidate(CandidateJob& job, uint32* firstSuccess) noexcept {
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& run = *static_cast<CandidateJob*>(context);
            Candidate& candidate = *run.candidate;
            candidate.status =
                PackCharts(*run.packer, candidate.charts.View(), candidate.scale, *run.scratch,
                           run.abort, candidate.efficiency, candidate.fit);
        },
        &job);
    if (firstSuccess == nullptr || !job.candidate->fit) {
        return;
    }

    uint32 expected = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(firstSuccess);
    while (job.abort.candidate < expected &&
           !platform::AtomicCompareExchangeWeak<platform::MemoryOrder::Relaxed,
                                                platform::MemoryOrder::Relaxed>(
               firstSuccess, expected, job.abort.candidate)) {
    }
}

Result<void> CopyCharts(Array<LightmapChart>& target, Span<const LightmapChart> source) noexcept {
    target.Clear();
    return target.TryAppend(source);
}

// 선형 탐색 한 차례다: 배율 scale, scale × 0.5, …의 후보를 시도해 첫 성공 번호를 돌려준다(없으면
// 후보 수). 병렬이어도 결과는 차례로 시도한 것과 같다.
Result<uint32> TryLinearRound(const Packer& packer, Span<const LightmapChart> charts, float scale,
                              Span<Candidate> candidates, WorkerScheduler* scheduler,
                              Allocator& scratch) noexcept {
    for (Candidate& candidate : candidates) {
        if (auto copied = CopyCharts(candidate.charts, charts); !copied) {
            return Result<uint32>::Failure(copied.Error());
        }

        candidate.scale = scale;
        candidate.fit = false;
        candidate.status = Result<void>::Success();
        scale *= LinearSearchStep;
    }

    const uint32 count = static_cast<uint32>(candidates.Size());
    uint32 firstSuccess = count;
    if (scheduler == nullptr || count == 1) {
        for (uint32 index = 0; index < count; ++index) {
            CandidateJob job{&packer, &candidates[index], &scratch, AbortCheck{}};
            RunCandidate(job, nullptr);
            if (!candidates[index].status) {
                return Result<uint32>::Failure(candidates[index].status.Error());
            }

            if (candidates[index].fit) {
                return Result<uint32>::Success(index);
            }
        }

        return Result<uint32>::Success(count);
    }

    auto ran = ParallelFor(*scheduler, scratch, count, [&](usize begin, usize end) noexcept {
        for (usize index = begin; index < end; ++index) {
            CandidateJob job{&packer, &candidates[index], &scratch,
                             AbortCheck{&firstSuccess, static_cast<uint32>(index)}};
            RunCandidate(job, &firstSuccess);
        }
    });
    if (!ran) {
        return Result<uint32>::Failure(ran.Error());
    }

    // 첫 성공보다 앞선 후보는 모두 끝까지 돌았다(중단은 뒤 후보만). 그 가운데 오류가 있으면 오류다.
    for (uint32 index = 0; index < count; ++index) {
        if (!candidates[index].status) {
            return Result<uint32>::Failure(candidates[index].status.Error());
        }

        if (candidates[index].fit) {
            return Result<uint32>::Success(index);
        }
    }

    return Result<uint32>::Success(count);
}

// UE FindBestPacking이다. 성공하면 charts가 마지막 성공 배치다.
Result<void> FindBestPacking(const LightmapUvLayoutInput& input, Packer& packer,
                             Array<LightmapChart>& charts, Allocator& scratch, float& efficiency,
                             LightmapUvLayoutFailure* failure) noexcept {
    const uint64 texels = static_cast<uint64>(packer.resolution) * packer.resolution;
    auto fail = [&](LightmapUvLayoutFailureReason reason) noexcept {
        if (failure != nullptr) {
            failure->reason = reason;
            failure->chartCount = static_cast<uint32>(charts.Size());
            failure->resolution = packer.resolution;
        }

        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    };

    if (charts.Size() > texels) {
        return fail(LightmapUvLayoutFailureReason::TooManyCharts);
    }

    float total = 0.0f;
    for (const LightmapChart& chart : charts) {
        total += chart.uvArea * chart.worldScale.x * chart.worldScale.y;
    }

    if (!(total > 0.0f) || !math::IsFinite(total)) {
        return fail(LightmapUvLayoutFailureReason::InvalidArea);
    }

    packer.totalUvArea = total;
    const float resolution = static_cast<float>(packer.resolution);
    float scaleFail = resolution * math::Sqrt(1.0f / total);
    float scalePass = resolution * math::Sqrt(LinearSearchStart / total);
    const bool parallel = input.scheduler != nullptr &&
                          charts.Size() >= input.parallelChartThreshold &&
                          packer.resolution >= LightmapUvParallelResolutionThreshold;
    Array<Candidate> candidates(scratch);
    const uint32 candidateCount = parallel ? 1 + LightmapUvParallelAheadCount : 1;
    for (uint32 index = 0; index < candidateCount; ++index) {
        if (auto made = candidates.TryEmplaceBack(scratch); !made) {
            return Result<void>::Failure(made.Error());
        }
    }

    // 선형 탐색: 0.5배씩 줄이며 첫 성공을 찾는다. 배율이 작아지면 chart가 고정 소수 한 점으로
    // 붕괴해 래스터가 비고 (0, 0)에 놓이므로 반드시 끝난다(UE도 같은 이유로 끝난다).
    Array<LightmapChart> lastPass(scratch);
    float lastEfficiency = 0.0f;
    for (;;) {
        auto round = TryLinearRound(packer, charts.View(), scalePass, candidates.View(),
                                    parallel ? input.scheduler : nullptr, scratch);
        if (!round) {
            return Result<void>::Failure(round.Error());
        }

        const uint32 success = round.Value();
        for (uint32 index = 0; index < success; ++index) {
            scaleFail = scalePass;
            scalePass *= LinearSearchStep;
        }

        if (success < candidateCount) {
            Candidate& passed = candidates[success];
            if (auto copied = CopyCharts(charts, passed.charts.View()); !copied) {
                return copied;
            }

            lastEfficiency = passed.efficiency;
            if (auto copied = CopyCharts(lastPass, charts.View()); !copied) {
                return copied;
            }

            break;
        }
    }

    // 이분 탐색.
    for (uint32 step = 0; step < BinarySearchSteps; ++step) {
        const float scale = 0.5f * (scaleFail + scalePass);
        float stepEfficiency = 0.0f;
        bool fit = false;
        if (auto packed = PackCharts(packer, charts.View(), scale, scratch, AbortCheck{},
                                     stepEfficiency, fit);
            !packed) {
            return packed;
        }

        if (!fit) {
            scaleFail = scale;
            continue;
        }

        if (auto copied = CopyCharts(lastPass, charts.View()); !copied) {
            return copied;
        }

        const float gain = EfficiencyPercent * math::Abs(stepEfficiency - lastEfficiency);
        lastEfficiency = stepEfficiency;
        if (gain <= EfficiencyEarlyOutPercent) {
            break;
        }

        scalePass = scale;
    }

    // 마지막 단계가 실패였을 수 있으니 마지막 성공 배치로 되돌린다.
    if (auto copied = CopyCharts(charts, lastPass.View()); !copied) {
        return copied;
    }

    efficiency = lastEfficiency;
    return Result<void>::Success();
}

} // namespace

Result<void> LayoutLightmapUvs(const LightmapUvLayoutInput& input, LightmapUvLayoutResult& out,
                               LightmapUvLayoutFailure* failure) noexcept {
    const usize wedges = input.positions.Size();
    if (input.overlapping == nullptr || wedges % 3 != 0 || input.normals.Size() != wedges ||
        input.texCoords.Size() != wedges || wedges > NumericLimits<uint32>::Max() ||
        input.overlapping->starts.Size() != wedges + 1 ||
        input.minLightmapResolution < MinLayoutResolutionSetting ||
        input.minLightmapResolution > MaxLayoutResolutionSetting) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 겹침 테이블이 이 입력의 것이어야 한다(다른 메시의 테이블이면 범위 밖 접근이다).
    for (const uint32 wedge : input.overlapping->items) {
        if (wedge >= wedges) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Allocator& scratch = input.scratch != nullptr ? *input.scratch : out.texCoords.GetAllocator();
    LightmapCharts found(scratch);
    if (auto charted = FindLightmapCharts(input, scratch, found); !charted) {
        return charted;
    }

    Packer packer{found, input.minLightmapResolution - LightmapPaddingTexels, 0.0f};
    float efficiency = 0.0f;
    if (auto packed = FindBestPacking(input, packer, found.charts, scratch, efficiency, failure);
        !packed) {
        return packed;
    }

    Array<Vec2> texCoords(out.texCoords.GetAllocator());
    if (auto resized = texCoords.TryResize(wedges); !resized) {
        return resized;
    }

    Array<uint32> triangleOrder(out.triangleOrder.GetAllocator());
    if (auto resized = triangleOrder.TryResize(found.sortedTris.Size()); !resized) {
        return resized;
    }

    usize committed = 0;

    // UE CommitPackedUVs: 배율과 편향을 해상도로 나눠 [0, 1]로 옮긴다. UE FVector2f operator/=는
    // 역수를 곱한다(1/R × 성분 — 직접 나누면 마지막 bit가 다르다).
    const float inverse = 1.0f / static_cast<float>(packer.resolution);
    for (LightmapChart& chart : found.charts) {
        chart.packingScaleU =
            Vec2(chart.packingScaleU.x * inverse, chart.packingScaleU.y * inverse);
        chart.packingScaleV =
            Vec2(chart.packingScaleV.x * inverse, chart.packingScaleV.y * inverse);
        chart.packingBias = Vec2(chart.packingBias.x * inverse, chart.packingBias.y * inverse);
        for (uint32 tri = chart.firstTri; tri < chart.lastTri; ++tri) {
            for (uint32 k = 0; k < 3; ++k) {
                const uint32 index = 3 * found.sortedTris[tri] + k;
                texCoords[index] = PackUv(found.texCoords[index], chart);
            }

            ROCKS_ASSERT(committed < triangleOrder.Size());
            triangleOrder[committed++] = found.sortedTris[tri];
        }
    }

    // chart 범위는 정렬된 삼각형을 빠짐없이 한 번씩 나눈다(UE와 같다).
    ROCKS_ASSERT(committed == triangleOrder.Size());
    out.texCoords = Move(texCoords);
    out.triangleOrder = Move(triangleOrder);
    out.chartCount = static_cast<uint32>(found.charts.Size());
    out.efficiency = efficiency;
    return Result<void>::Success();
}

} // namespace rocks::mesh_build
