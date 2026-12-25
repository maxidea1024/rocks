#include <Renderer/PostSmaa.h>

#include <Core/Math/MathUtility.h>

// SMAA 품질 값과 넓이 테이블이다(Docs/Design/Renderer 53.8절 FU8). 테이블 계산은 원본 SMAA
// AreaTex.py를 옮긴 것이다.
//
// Copyright (C) 2013 Jorge Jimenez (jorge@iryoku.com)
// Copyright (C) 2013 Jose I. Echevarria (joseignacioechevarria@gmail.com)
// Copyright (C) 2013 Belen Masia (bmasia@unizar.es)
// Copyright (C) 2013 Fernando Navarro (fernandn@microsoft.com)
// Copyright (C) 2013 Diego Gutierrez (diegog@unizar.es)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// this software and associated documentation files (the "Software"), to deal in
// the Software without restriction, including without limitation the rights to
// use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
// the Software, and to permit persons to whom the Software is furnished to do so,
// subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software. As clarification, there is no
// requirement that the copyright notice and permission be included in binary
// distributions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
// FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
// COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
// IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
// CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
namespace rocks::render {

namespace smaa_detail {

constexpr SmaaPreset Presets[LastSmaaQuality + 1] = {
    {0.15f, 4, 0, 1.0f}, {0.1f, 8, 0, 1.0f}, {0.1f, 16, 8, 0.25f}, {0.05f, 32, 16, 0.25f}};

constexpr uint32 PatternCount = 16;
constexpr int32 LineCellSize = 16;
constexpr int32 DiagonalCellSize = 20;
constexpr int32 DiagonalLeft = SmaaAreaWidth / 2;
constexpr double ByteScale = 255.0;

struct Areas {
    double first = 0.0;
    double second = 0.0;
};

struct Point {
    double x = 0.0;
    double y = 0.0;
};

// 직선 (a, b)가 화소 [x, x + 1]에서 축의 위와 아래로 자르는 넓이다.
Areas LineAreas(Point a, Point b, double x) noexcept {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double end = x + 1.0;
    const double y1 = a.y + dy * (x - a.x) / dx;
    const double y2 = a.y + dy * (end - a.x) / dx;
    const bool inside = (x >= a.x && x < b.x) || (end > a.x && end <= b.x);
    if (!inside) {
        return Areas{};
    }

    constexpr double Flat = 1.0e-4;
    if ((y1 < 0.0) == (y2 < 0.0) || math::Abs(y1) < Flat || math::Abs(y2) < Flat) {
        const double area = (y1 + y2) / 2.0;
        return area < 0.0 ? Areas{-area, 0.0} : Areas{0.0, area};
    }

    // 화소 안에서 축을 지난다: 두 삼각형이다.
    const double crossing = -a.y * dx / dy + a.x;
    const double fraction = crossing - math::Floor(crossing);
    const double area1 = crossing > a.x ? y1 * fraction / 2.0 : 0.0;
    const double area2 = crossing < b.x ? y2 * (1.0 - fraction) / 2.0 : 0.0;
    const double larger = math::Abs(area1) > math::Abs(area2) ? area1 : -area2;
    return larger < 0.0 ? Areas{math::Abs(area1), math::Abs(area2)}
                        : Areas{math::Abs(area2), math::Abs(area1)};
}

// 짧은 U자 무늬를 부드럽게 한다. 길이 32부터는 그대로다.
double SmoothArea(double length, double area) noexcept {
    const double root = math::Sqrt(area * 2.0) * 0.5;
    return root + (area - root) * math::Clamp(length / 32.0, 0.0, 1.0);
}

// 선 양 끝에서 가로지르는 가장자리의 조합(bit 0 왼쪽 아래, 1 오른쪽 아래, 2 왼쪽 위, 3 오른쪽
// 위)마다의 넓이다. left·right는 선 양 끝까지의 거리다.
Areas LinePatternAreas(uint32 pattern, double left, double right) noexcept {
    const double length = left + right + 1.0;
    const double half = length / 2.0;
    const uint32 leftEdges = pattern & 5u;
    const uint32 rightEdges = pattern & 10u;
    const bool leftOpen = leftEdges == 0 || leftEdges == 5;
    const bool rightOpen = rightEdges == 0 || rightEdges == 10;
    if (leftOpen && rightOpen) {
        return Areas{};
    }

    double leftHeight = (pattern & 4u) != 0 ? 0.5 : -0.5;
    double rightHeight = (pattern & 8u) != 0 ? 0.5 : -0.5;
    if (rightEdges == 0) {
        return left <= right ? LineAreas({0.0, leftHeight}, {half, 0.0}, left) : Areas{};
    }

    if (leftEdges == 0) {
        return left >= right ? LineAreas({half, 0.0}, {length, rightHeight}, left) : Areas{};
    }

    if ((leftEdges == 1 && rightEdges == 2) || (leftEdges == 4 && rightEdges == 8)) {
        const Areas a = LineAreas({0.0, leftHeight}, {half, 0.0}, left);
        const Areas b = LineAreas({half, 0.0}, {length, rightHeight}, left);
        return Areas{SmoothArea(length, a.first) + SmoothArea(length, b.first),
                     SmoothArea(length, a.second) + SmoothArea(length, b.second)};
    }

    // 한쪽 끝에 두 가장자리가 다 있으면 다른 쪽의 반대편으로 이어진다.
    if (leftOpen) {
        leftHeight = -rightHeight;
    }

    if (rightOpen) {
        rightHeight = -leftHeight;
    }

    return LineAreas({0.0, leftHeight}, {length, rightHeight}, left);
}

// 직선 (a, b)의 오른쪽 아래에 있는 화소 (x, y)의 표본 비율이다. 한 줄에서 안쪽 표본은 끝까지
// 이어지므로 줄마다 첫 안쪽 표본만 찾는다.
double DiagonalCoverage(Point a, Point b, double x, double y) noexcept {
    // 길이가 0인 선은 다 덮은 것으로 본다(원본과 같다).
    if (a.x == b.x && a.y == b.y) {
        return 1.0;
    }

    constexpr int32 Samples = 30;
    const double middleX = (a.x + b.x) / 2.0;
    const double middleY = (a.y + b.y) / 2.0;
    const double normalX = b.y - a.y;
    const double normalY = a.x - b.x;
    int32 inside = 0;
    for (int32 row = 0; row < Samples; ++row) {
        const double sampleY = y + row / static_cast<double>(Samples - 1);
        int32 low = 0;
        int32 high = Samples;
        while (low < high) {
            const int32 middle = (low + high) / 2;
            const double sampleX = x + middle / static_cast<double>(Samples - 1);
            if (normalX * (sampleX - middleX) + normalY * (sampleY - middleY) > 0.0) {
                high = middle;
            } else {
                low = middle + 1;
            }
        }

        inside += Samples - low;
    }

    return inside / static_cast<double>(Samples * Samples);
}

// 대각선 무늬 하나는 시작점과 끝점의 어긋남 둘이다. 두 직선의 평균을 쓴다(하나면 같은 값 둘).
struct DiagonalLine {
    int32 startX = 0;
    int32 startY = 0;
    int32 endX = 0;
    int32 endY = 0;
};

constexpr DiagonalLine DiagonalLines[PatternCount][2] = {
    {{1, 1, 1, 1}, {1, 0, 1, 0}}, {{1, 0, 0, 0}, {1, 0, 1, 0}}, {{0, 0, 1, 0}, {1, 0, 1, 0}},
    {{1, 0, 1, 0}, {1, 0, 1, 0}}, {{1, 1, 0, 0}, {1, 1, 1, 0}}, {{1, 1, 0, 0}, {1, 0, 1, 0}},
    {{1, 1, 1, 0}, {1, 1, 1, 0}}, {{1, 1, 1, 0}, {1, 0, 1, 0}}, {{0, 0, 1, 1}, {1, 0, 1, 1}},
    {{1, 0, 1, 1}, {1, 0, 1, 1}}, {{0, 0, 1, 1}, {1, 0, 1, 0}}, {{1, 0, 1, 1}, {1, 0, 1, 0}},
    {{1, 1, 1, 1}, {1, 1, 1, 1}}, {{1, 1, 1, 1}, {1, 0, 1, 1}}, {{1, 1, 1, 1}, {1, 1, 1, 0}},
    {{1, 1, 1, 1}, {1, 0, 1, 0}}};

Areas DiagonalLineAreas(const DiagonalLine& line, int32 left, int32 right) noexcept {
    const double length = left + right + 1;
    const Point a{static_cast<double>(line.startX), static_cast<double>(line.startY)};
    const Point b{line.endX + length, line.endY + length};
    return Areas{1.0 - DiagonalCoverage(a, b, 1.0 + left, left),
                 DiagonalCoverage(a, b, 1.0 + left, 1.0 + left)};
}

// 무늬마다 테이블에서의 칸 자리다.
struct Cell {
    int32 x = 0;
    int32 y = 0;
};

constexpr Cell LineCells[PatternCount] = {{0, 0}, {3, 0}, {0, 3}, {3, 3}, {1, 0}, {4, 0},
                                          {1, 3}, {4, 3}, {0, 1}, {3, 1}, {0, 4}, {3, 4},
                                          {1, 1}, {4, 1}, {1, 4}, {4, 4}};
constexpr Cell DiagonalCells[PatternCount] = {{0, 0}, {1, 0}, {0, 2}, {1, 2}, {2, 0}, {3, 0},
                                              {2, 2}, {3, 2}, {0, 1}, {1, 1}, {0, 3}, {1, 3},
                                              {2, 1}, {3, 1}, {2, 3}, {3, 3}};

void WriteTexel(Span<uint8> out, int32 x, int32 y, Areas areas) noexcept {
    const usize index = (static_cast<usize>(y) * SmaaAreaWidth + static_cast<usize>(x)) * 2;
    out[index] = static_cast<uint8>(ByteScale * areas.first);
    out[index + 1] = static_cast<uint8>(ByteScale * areas.second);
}

} // namespace smaa_detail

SmaaPreset MakeSmaaPreset(uint32 quality) noexcept {
    return smaa_detail::Presets[math::Min(quality, LastSmaaQuality)];
}

bool BuildSmaaAreaTexels(Span<uint8> out) noexcept {
    using namespace smaa_detail;
    if (out.Size() < SmaaAreaBytes) {
        return false;
    }

    for (usize index = 0; index < SmaaAreaBytes; ++index) {
        out[index] = 0;
    }

    for (uint32 pattern = 0; pattern < PatternCount; ++pattern) {
        const Cell line = LineCells[pattern];
        for (int32 y = 0; y < LineCellSize; ++y) {
            for (int32 x = 0; x < LineCellSize; ++x) {
                // 거리의 제곱근으로 담아 긴 선까지 넣는다.
                WriteTexel(out, line.x * LineCellSize + x, line.y * LineCellSize + y,
                           LinePatternAreas(pattern, static_cast<double>(x * x),
                                            static_cast<double>(y * y)));
            }
        }

        const Cell diagonal = DiagonalCells[pattern];
        for (int32 y = 0; y < DiagonalCellSize; ++y) {
            for (int32 x = 0; x < DiagonalCellSize; ++x) {
                const Areas a = DiagonalLineAreas(DiagonalLines[pattern][0], x, y);
                const Areas b = DiagonalLineAreas(DiagonalLines[pattern][1], x, y);
                WriteTexel(out, DiagonalLeft + diagonal.x * DiagonalCellSize + x,
                           diagonal.y * DiagonalCellSize + y,
                           Areas{(a.first + b.first) / 2.0, (a.second + b.second) / 2.0});
            }
        }
    }

    return true;
}

} // namespace rocks::render
