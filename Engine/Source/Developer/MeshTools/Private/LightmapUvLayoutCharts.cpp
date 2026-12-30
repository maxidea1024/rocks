#include "LightmapIntroSort.h"
#include "LightmapUvChart.h"

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

// 라이트맵 UV chart 찾기·잇기다(Docs/Design/Ignis 5.3절 1–3, UE FChartFinder::FindCharts —
// LayoutUV.cpp CHART_JOINING 경로, 판 10). 식·연산 순서·정렬(UE IntroSort)을 UE와 같게 둔다.
namespace rocks::mesh_build {

namespace {

// UE FLT_MAX다(chart UV 범위의 시작 값).
constexpr float LargestFloat = NumericLimits<float>::Max();

// wedge에 평행 이동 짝이 없음 표지다.
constexpr int32 NoTranslatedMatch = -1;

// 같은 삼각형의 다음 칸이다(UE 3 * Tri + (i + k) % 3).
uint32 TriangleCorner(uint32 triangle, uint32 wedge, uint32 step) noexcept {
    return 3 * triangle + (wedge + step) % 3;
}

Vec2 LayoutSubtract(const Vec2& a, const Vec2& b) noexcept {
    return Vec2(a.x - b.x, a.y - b.y);
}

Vec3 LayoutSubtract(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(a.x - b.x, a.y - b.y, a.z - b.z);
}

// UE FVector3f::Length·FVector2f::Length와 같은 합 순서다.
float LayoutLength(const Vec3& value) noexcept {
    return math::Sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
}

float LayoutLength(const Vec2& value) noexcept {
    return math::Sqrt(value.x * value.x + value.y * value.y);
}

bool UvNearlyZero(const Vec2& value, float tolerance) noexcept {
    return math::Abs(value.x) <= tolerance && math::Abs(value.y) <= tolerance;
}

// UE FDisjointSet::Union(splicing — 큰 번호를 부모로).
void UnionChartSets(Span<uint32> parents, uint32 x, uint32 y) noexcept {
    uint32 px = parents[x];
    uint32 py = parents[y];
    while (px != py) {
        if (px < py) {
            parents[x] = py;
            if (x == px) {
                return;
            }

            x = px;
            px = parents[x];
        } else {
            parents[y] = px;
            if (y == py) {
                return;
            }

            y = py;
            py = parents[y];
        }
    }
}

// UE FDisjointSet::Find(경로 압축).
uint32 FindChartRoot(Span<uint32> parents, uint32 index) noexcept {
    const uint32 start = index;
    uint32 root = parents[index];
    while (root != index) {
        index = root;
        root = parents[index];
    }

    index = start;
    uint32 parent = parents[index];
    while (parent != root) {
        parents[index] = root;
        index = parent;
        parent = parents[index];
    }

    return root;
}

// chart 찾기 중의 판정 도우미다(UE FChartFinder의 PositionsMatch·NormalsMatch·UVsMatch·
// TriangleUVArea — 모두 입력 UV를 본다).
struct ChartFinder {
    const LightmapUvLayoutInput& input;

    bool PositionsMatch(uint32 a, uint32 b) const noexcept {
        return IsNearlyZero(LayoutSubtract(input.positions[a], input.positions[b]),
                            MeshPointsSameThreshold);
    }

    bool NormalsMatch(uint32 a, uint32 b) const noexcept {
        return IsNearlyZero(LayoutSubtract(input.normals[a], input.normals[b]),
                            MeshNormalsSameThreshold);
    }

    bool UvsMatch(uint32 a, uint32 b) const noexcept {
        return UvNearlyZero(LayoutSubtract(input.texCoords[a], input.texCoords[b]),
                            LightmapUvSameThreshold);
    }

    // 부호 있는 UV 면적이다.
    float TriangleUvArea(uint32 triangle) const noexcept {
        const Vec2 edge1 =
            LayoutSubtract(input.texCoords[3 * triangle + 1], input.texCoords[3 * triangle]);
        const Vec2 edge2 =
            LayoutSubtract(input.texCoords[3 * triangle + 2], input.texCoords[3 * triangle]);
        return 0.5f * (edge1.x * edge2.y - edge1.y * edge2.x);
    }
};

void DisconnectChart(Span<LightmapChart> charts, LightmapChart& chart, uint32 side) noexcept {
    if (chart.join[side] != LightmapNoJoin) {
        charts[static_cast<usize>(chart.join[side])].join[side ^ 1] = LightmapNoJoin;
        chart.join[side] = LightmapNoJoin;
    }
}

// 같은 위치 wedge 쌍마다 같은 chart로 묶을지(변·UV·winding 일치), 평행 이동만 다른 변으로 기록할지
// 정한다.
void UnionTriangles(const ChartFinder& finder, const OverlappingWedges& overlapping,
                    Span<int32> translated, Span<uint32> parents) noexcept {
    const uint32 indexCount = static_cast<uint32>(finder.input.positions.Size());
    const Span<const Vec2> uvs = finder.input.texCoords;
    for (uint32 i = 0; i < indexCount; ++i) {
        for (const uint32 j : overlapping.Row(i)) {
            if (j <= i) {
                continue;
            }

            const uint32 triI = i / 3;
            const uint32 triJ = j / 3;
            if (!finder.PositionsMatch(i, j)) {
                continue;
            }

            const uint32 i1 = TriangleCorner(triI, i, 1);
            const uint32 i2 = TriangleCorner(triI, i, 2);
            const uint32 j1 = TriangleCorner(triJ, j, 1);
            const uint32 j2 = TriangleCorner(triJ, j, 2);
            const bool edgeMatch21 = finder.PositionsMatch(i2, j1);
            const bool edgeMatch12 = finder.PositionsMatch(i1, j2);
            if (!edgeMatch21 && !edgeMatch12) {
                continue;
            }

            const uint32 ie = edgeMatch21 ? i2 : i1;
            const uint32 je = edgeMatch21 ? j1 : j2;
            const bool uvMatch = finder.UvsMatch(i, j) && finder.UvsMatch(ie, je);
            const bool windingMatch =
                finder.TriangleUvArea(triI) * finder.TriangleUvArea(triJ) >= 0.0f;
            if (uvMatch && windingMatch) {
                UnionChartSets(parents, triI, triJ);
                continue;
            }

            if (!finder.NormalsMatch(i, j) || !finder.NormalsMatch(ie, je)) {
                continue;
            }

            // 평행 이동하면 맞는 변인지 본다(거울일 수 있다).
            const Vec2 edgeI = LayoutSubtract(uvs[ie], uvs[i]);
            const Vec2 edgeJ = LayoutSubtract(uvs[je], uvs[j]);
            if (!UvNearlyZero(LayoutSubtract(edgeI, edgeJ), LightmapUvSameThreshold)) {
                continue;
            }

            const uint32 edgeWedgeI = edgeMatch21 ? i2 : i;
            const uint32 edgeWedgeJ = edgeMatch21 ? j : j2;

            // 변마다 짝 하나만 둔다.
            if (translated[edgeWedgeI] == NoTranslatedMatch &&
                translated[edgeWedgeJ] == NoTranslatedMatch) {
                translated[edgeWedgeI] = static_cast<int32>(edgeWedgeJ);
                translated[edgeWedgeJ] = static_cast<int32>(edgeWedgeI);
            }
        }
    }
}

// 정렬된 삼각형으로 chart를 만든다(같은 뿌리가 하나의 chart — 뿌리 오름차순).
Result<void> BuildCharts(const LightmapUvLayoutInput& input, Span<const uint32> parents,
                         Span<int32> rootToChart, LightmapCharts& out) noexcept {
    const uint32 triCount = static_cast<uint32>(out.sortedTris.Size());
    int32 nextId = 0;
    for (uint32 tri = 0; tri < triCount;) {
        auto made = out.charts.TryEmplaceBack();
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        LightmapChart& chart = *made.Value();
        chart.id = nextId++;
        chart.minUv = Vec2(LargestFloat, LargestFloat);
        chart.maxUv = Vec2(-LargestFloat, -LargestFloat);
        chart.firstTri = tri;
        const uint32 root = parents[out.sortedTris[tri]];
        rootToChart[root] = static_cast<int32>(out.charts.Size() - 1);
        for (; tri < triCount && parents[out.sortedTris[tri]] == root; ++tri) {
            Vec3 positions[3];
            Vec2 uvs[3];
            for (uint32 k = 0; k < 3; ++k) {
                const uint32 index = 3 * out.sortedTris[tri] + k;
                positions[k] = input.positions[index];
                uvs[k] = out.texCoords[index];
                chart.minUv.x = math::Min(chart.minUv.x, uvs[k].x);
                chart.minUv.y = math::Min(chart.minUv.y, uvs[k].y);
                chart.maxUv.x = math::Max(chart.maxUv.x, uvs[k].x);
                chart.maxUv.y = math::Max(chart.maxUv.y, uvs[k].y);
            }

            const Vec3 edge1 = LayoutSubtract(positions[1], positions[0]);
            const Vec3 edge2 = LayoutSubtract(positions[2], positions[0]);
            const Vec3 edge3 = LayoutSubtract(positions[2], positions[1]);
            const Vec2 edgeUv1 = LayoutSubtract(uvs[1], uvs[0]);
            const Vec2 edgeUv2 = LayoutSubtract(uvs[2], uvs[0]);
            const Vec2 edgeUv3 = LayoutSubtract(uvs[2], uvs[1]);
            chart.uvArea += 0.5f * math::Abs(edgeUv1.x * edgeUv2.y - edgeUv1.y * edgeUv2.x);
            chart.uvLengthSum +=
                LayoutLength(edgeUv1) + LayoutLength(edgeUv2) + LayoutLength(edgeUv3);
            chart.worldLengthSum += LayoutLength(edge1) + LayoutLength(edge2) + LayoutLength(edge3);
        }

        chart.lastTri = tri;
    }

    return Result<void>::Success();
}

// 평행 이동 짝이 있는 변으로 chart 사이의 잇기 후보(Join)를 정한다.
void FindJoins(const ChartFinder& finder, Span<const int32> translated, Span<const uint32> parents,
               Span<const int32> rootToChart, LightmapCharts& out) noexcept {
    const Span<LightmapChart> charts = out.charts.View();
    for (usize i = 0; i < charts.Size(); ++i) {
        const LightmapChart& chart = charts[i];
        for (uint32 tri = chart.firstTri; tri < chart.lastTri; ++tri) {
            for (uint32 k = 0; k < 3; ++k) {
                const uint32 index = 3 * out.sortedTris[tri] + k;
                if (translated[index] == NoTranslatedMatch) {
                    continue;
                }

                const uint32 v0i = index;
                const uint32 v0j = static_cast<uint32>(translated[index]);
                const uint32 triI = v0i / 3;
                const uint32 triJ = v0j / 3;

                // 한 방향만 본다.
                if (triJ <= triI) {
                    continue;
                }

                const uint32 v1i = TriangleCorner(triI, v0i, 1);
                const uint32 v1j = TriangleCorner(triJ, v0j, 1);
                const int32 chartI = static_cast<int32>(i);
                const int32 chartJ = rootToChart[parents[triJ]];
                const Vec2 uv0i = out.texCoords[v0i];
                const Vec2 uv1i = out.texCoords[v1i];
                const Vec2 uv0j = out.texCoords[v0j];
                const Vec2 uv1j = out.texCoords[v1j];
                const Vec2 edgeUvI = LayoutSubtract(uv1i, uv0i);
                const bool mirrored =
                    finder.TriangleUvArea(triI) * finder.TriangleUvArea(triJ) < 0.0f;
                const Vec2 translation = LayoutSubtract(uv0i, uv1j);
                LightmapChart& chartA = charts[static_cast<usize>(chartI)];
                LightmapChart& chartB = charts[static_cast<usize>(chartJ)];
                for (uint32 side = 0; side < LightmapJoinSides; ++side) {
                    // UE와 같이 거울 짝은 잇지 않는다.
                    if (mirrored) {
                        continue;
                    }

                    // 이미 다른 chart와 이어졌다.
                    if (chartA.join[side ^ 0] != LightmapNoJoin ||
                        chartB.join[side ^ 1] != LightmapNoJoin) {
                        continue;
                    }

                    const uint32 sign = side & 1;
                    const uint32 axis = side >> 1;

                    // 두 경계 판정 모두 지금 chart(A)의 범위를 본다(UE와 같다).
                    const bool axisAligned =
                        math::Abs(AxisComponent(edgeUvI, axis)) < LightmapUvSameThreshold;
                    const bool borderA =
                        math::Abs(AxisComponent(uv0i, axis) -
                                  ((sign ^ 0) != 0 ? AxisComponent(chartA.maxUv, axis)
                                                   : AxisComponent(chartA.minUv, axis))) <
                        LightmapUvSameThreshold;
                    const bool borderB =
                        math::Abs(AxisComponent(uv0j, axis) -
                                  ((sign ^ 1) != 0 ? AxisComponent(chartA.maxUv, axis)
                                                   : AxisComponent(chartA.minUv, axis))) <
                        LightmapUvSameThreshold;
                    if (!axisAligned || !borderA || !borderB) {
                        continue;
                    }

                    const Vec2 centerA(0.5f * (chartA.minUv.x + chartA.maxUv.x),
                                       0.5f * (chartA.minUv.y + chartA.maxUv.y));
                    Vec2 centerB(0.5f * (chartB.minUv.x + chartB.maxUv.x),
                                 0.5f * (chartB.minUv.y + chartB.maxUv.y));
                    const Vec2 extentA(0.5f * (chartA.maxUv.x - chartA.minUv.x),
                                       0.5f * (chartA.maxUv.y - chartA.minUv.y));
                    const Vec2 extentB(0.5f * (chartB.maxUv.x - chartB.minUv.x),
                                       0.5f * (chartB.maxUv.y - chartB.minUv.y));
                    centerB.x += translation.x;
                    centerB.y += translation.y;
                    const Vec2 centerDiff = LayoutSubtract(centerA, centerB);
                    const Vec2 extentDiff = LayoutSubtract(extentA, extentB);
                    const float direction = sign != 0 ? 1.0f : -1.0f;
                    const Vec2 separation(extentA.x + extentB.x + centerDiff.x * direction,
                                          extentA.y + extentB.y + centerDiff.y * direction);
                    const bool centerMatch =
                        math::Abs(AxisComponent(centerDiff, axis ^ 1)) < LightmapUvSameThreshold;
                    const bool extentMatch =
                        math::Abs(AxisComponent(extentDiff, axis ^ 1)) < LightmapUvSameThreshold;
                    const bool separate =
                        math::Abs(AxisComponent(separation, axis ^ 0)) < LightmapUvSameThreshold;
                    if (!centerMatch || !extentMatch || !separate) {
                        continue;
                    }

                    chartA.join[side ^ 0] = chartJ;
                    chartB.join[side ^ 1] = chartI;
                    break;
                }
            }
        }
    }
}

// 잇기 고리를 끊는다(축마다).
void BreakJoinLoops(Span<LightmapChart> charts) noexcept {
    for (uint32 axis = 0; axis < 2; ++axis) {
        const uint32 side = axis << 1;
        for (usize i = 0; i < charts.Size(); ++i) {
            int32 j = charts[i].join[side ^ 1];
            while (j != LightmapNoJoin) {
                const int32 next = charts[static_cast<usize>(j)].join[side ^ 1];
                if (next == static_cast<int32>(i)) {
                    charts[i].join[side ^ 0] = LightmapNoJoin;
                    charts[static_cast<usize>(j)].join[side ^ 1] = LightmapNoJoin;
                    break;
                }

                j = next;
            }
        }
    }
}

// 행 먼저, 그다음 열로 이어진 chart를 합친다(합친 chart의 UV를 옮기고 삼각형을 한 구간으로 모은다).
Result<void> JoinCharts(Allocator& scratch, LightmapCharts& out) noexcept {
    const Span<LightmapChart> charts = out.charts.View();
    Array<uint32> joined(scratch);
    if (auto reserved = joined.TryReserve(out.sortedTris.Size()); !reserved) {
        return reserved;
    }

    for (uint32 axis = 0; axis < 2; ++axis) {
        const uint32 side = axis << 1;
        for (usize i = 0; i < charts.Size(); ++i) {
            LightmapChart& chartA = charts[i];
            if (chartA.firstTri == chartA.lastTri) {
                continue;
            }

            // 시작 chart(왼쪽·아래 끝)만 모은다. 나머지는 시작 chart가 끌어온다.
            if (chartA.join[side ^ 0] != LightmapNoJoin) {
                continue;
            }

            const uint32 firstTri = static_cast<uint32>(joined.Size());
            for (uint32 tri = chartA.firstTri; tri < chartA.lastTri; ++tri) {
                (void)joined.TryPushBack(out.sortedTris[tri]);
            }

            while (chartA.join[side ^ 1] != LightmapNoJoin) {
                LightmapChart& chartB = charts[static_cast<usize>(chartA.join[side ^ 1])];
                Vec2 translation = LayoutSubtract(chartA.minUv, chartB.minUv);
                AxisComponent(translation, axis) +=
                    AxisComponent(chartA.maxUv, axis) - AxisComponent(chartA.minUv, axis);
                for (uint32 tri = chartB.firstTri; tri < chartB.lastTri; ++tri) {
                    (void)joined.TryPushBack(out.sortedTris[tri]);
                    for (uint32 k = 0; k < 3; ++k) {
                        Vec2& uv = out.texCoords[3 * out.sortedTris[tri] + k];
                        uv.x += translation.x;
                        uv.y += translation.y;
                    }
                }

                chartA.join[side ^ 1] = chartB.join[side ^ 1];
                AxisComponent(chartA.maxUv, axis) +=
                    AxisComponent(chartB.maxUv, axis) - AxisComponent(chartB.minUv, axis);

                // 잇지 않은 축의 범위를 넓힌다(UE ChartJoiningLFix).
                AxisComponent(chartA.maxUv, axis ^ 1) =
                    math::Max(AxisComponent(chartA.maxUv, axis ^ 1),
                              AxisComponent(chartA.minUv, axis ^ 1) +
                                  (AxisComponent(chartB.maxUv, axis ^ 1) -
                                   AxisComponent(chartB.minUv, axis ^ 1)));
                chartA.uvLengthSum += chartB.uvLengthSum;
                chartA.worldLengthSum += chartB.worldLengthSum;
                chartA.worldScale.x += chartB.worldScale.x;
                chartA.worldScale.y += chartB.worldScale.y;
                chartA.uvArea += chartB.uvArea;
                chartB.firstTri = 0;
                chartB.lastTri = 0;
                chartB.uvLengthSum = 0.0f;
                chartB.worldLengthSum = 0.0f;
                chartB.uvArea = 0.0f;
                DisconnectChart(charts, chartB, side ^ 2);
                DisconnectChart(charts, chartB, side ^ 3);
            }

            chartA.firstTri = firstTri;
            chartA.lastTri = static_cast<uint32>(joined.Size());
        }

        // 빈 chart(합쳐진 것)를 뺀 모든 삼각형이 joined에 한 번씩 들어 있다(UE check와 같은 불변식
        // — 예약한 용량 안이라 추가는 실패하지 않는다).
        ROCKS_ASSERT(joined.Size() == out.sortedTris.Size());
        platform::MemoryCopy(out.sortedTris.Data(), joined.Data(), joined.Size() * sizeof(uint32));
        joined.Clear();
    }

    return Result<void>::Success();
}

} // namespace

Result<void> FindLightmapCharts(const LightmapUvLayoutInput& input, Allocator& scratch,
                                LightmapCharts& out) noexcept {
    const uint32 indexCount = static_cast<uint32>(input.positions.Size());
    const uint32 triCount = indexCount / 3;
    Array<int32> translated(scratch);
    if (auto resized = translated.TryResize(indexCount); !resized) {
        return resized;
    }

    for (int32& match : translated) {
        match = NoTranslatedMatch;
    }

    out.texCoords.Clear();
    if (auto appended = out.texCoords.TryAppend(input.texCoords); !appended) {
        return appended;
    }

    Array<uint32> parents(scratch);
    if (auto resized = parents.TryResize(triCount); !resized) {
        return resized;
    }

    for (uint32 tri = 0; tri < triCount; ++tri) {
        parents[tri] = tri;
    }

    const ChartFinder finder{input};
    UnionTriangles(finder, *input.overlapping, translated.View(), parents.View());

    // 삼각형을 chart(뿌리) 순으로 정렬한다. 같은 뿌리 안의 순서가 chart 합의 순서를 정하므로 UE
    // IntroSort를 그대로 쓴다.
    out.sortedTris.Clear();
    if (auto resized = out.sortedTris.TryResize(triCount); !resized) {
        return resized;
    }

    for (uint32 tri = 0; tri < triCount; ++tri) {
        (void)FindChartRoot(parents.View(), tri);
        out.sortedTris[tri] = tri;
    }

    const Span<const uint32> roots = parents.View();
    UeIntroSort(out.sortedTris.View(),
                [roots](uint32 a, uint32 b) noexcept { return roots[a] < roots[b]; });

    Array<int32> rootToChart(scratch);
    if (auto resized = rootToChart.TryResize(triCount); !resized) {
        return resized;
    }

    out.charts.Clear();
    if (auto built = BuildCharts(input, roots, rootToChart.View(), out); !built) {
        return built;
    }

    FindJoins(finder, translated.View(), roots, rootToChart.View(), out);
    BreakJoinLoops(out.charts.View());
    if (auto joined = JoinCharts(scratch, out); !joined) {
        return joined;
    }

    // 빈 chart를 뺀다(UE와 같이 끝 원소를 그 자리로 옮긴다 — 면적 합 순서가 같아진다).
    for (usize i = 0; i < out.charts.Size();) {
        if (out.charts[i].firstTri == out.charts[i].lastTri) {
            (void)out.charts.TryRemoveAtSwap(i);
        } else {
            ++i;
        }
    }

    for (LightmapChart& chart : out.charts) {
        const float scale =
            chart.uvLengthSum < UeSmallNumber ? 1.0f : chart.worldLengthSum / chart.uvLengthSum;
        chart.worldScale = Vec2(scale, scale);
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_build
