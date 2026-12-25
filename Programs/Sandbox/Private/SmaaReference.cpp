#include "SmaaReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace sandbox {

using namespace rocks;

namespace {

// 넓이 테이블의 직선·대각선 무늬 한 칸이다.
constexpr int32 LineCell = 16;
constexpr int32 DiagonalCell = 20;
constexpr int32 DiagonalLeft = render::SmaaAreaWidth / 2;

struct Pair {
    double first = 0.0;
    double second = 0.0;
};

// 가로선이면 그대로, 세로선이면 축을 바꿔 읽는다. along은 선을 따르는 자리, across는 선을
// 가로지르는 자리다.
struct LineView {
    const SmaaEdgeMap& edges;
    bool horizontal = true;

    bool OnLine(int32 along, int32 across) const noexcept {
        return horizontal ? edges.Top(along, across) : edges.Left(across, along);
    }

    bool Crosses(int32 along, int32 across) const noexcept {
        return horizontal ? edges.Left(along, across) : edges.Top(across, along);
    }

    // 자리 along의 앞쪽 경계에서 선이 끊기는가다(선의 두 쪽 가운데 하나라도 가로지른다).
    bool Broken(int32 along, int32 across) const noexcept {
        return Crosses(along, across) || Crosses(along, across - 1);
    }
};

Pair AreaTexel(Span<const uint8> area, int32 x, int32 y) noexcept {
    const usize at = (static_cast<usize>(y) * render::SmaaAreaWidth + static_cast<usize>(x)) * 2;
    return Pair{area[at] / 255.0, area[at + 1] / 255.0};
}

Pair LineArea(Span<const uint8> area, int32 before, int32 after, int32 firstCell,
              int32 secondCell) noexcept {
    const double x = firstCell * LineCell + platform::PlatformMath::Sqrt(double(before));
    const double y = secondCell * LineCell + platform::PlatformMath::Sqrt(double(after));
    const int32 column = static_cast<int32>(x);
    const int32 row = static_cast<int32>(y);
    Pair result;
    for (int32 corner = 0; corner < 4; ++corner) {
        const int32 dx = corner % 2;
        const int32 dy = corner / 2;
        const Pair texel = AreaTexel(area, column + dx, row + dy);
        const double weight =
            (dx == 0 ? 1.0 - (x - column) : x - column) * (dy == 0 ? 1.0 - (y - row) : y - row);
        result.first += texel.first * weight;
        result.second += texel.second * weight;
    }

    return result;
}

// 선 끝을 가로지르는 가장자리의 칸 번호다: 화소 쪽 3, 이웃 쪽 1, 둘 다 4.
int32 CrossingCell(const LineView& line, int32 along, int32 across) noexcept {
    return (line.Crosses(along, across) ? 3 : 0) + (line.Crosses(along, across - 1) ? 1 : 0);
}

Pair LineWeights(const LineView& line, const render::SmaaPreset& preset, Span<const uint8> area,
                 int32 along, int32 across) noexcept {
    // 한 걸음이 두 texel이고 앞쪽 탐색은 화소 자신에서 시작한다.
    const int32 beforeLimit = 2 * preset.searchSteps - 1;
    const int32 afterLimit = 2 * preset.searchSteps;
    int32 before = 0;
    while (before < beforeLimit && !line.Broken(along - before, across) &&
           line.OnLine(along - before - 1, across)) {
        ++before;
    }

    int32 after = 0;
    while (after < afterLimit && !line.Broken(along + after + 1, across) &&
           line.OnLine(along + after + 1, across)) {
        ++after;
    }

    const int32 start = along - before;
    const int32 end = along + after + 1;
    Pair weights = LineArea(area, before, after, CrossingCell(line, start, across),
                            CrossingCell(line, end, across));
    // 가까운 끝이 모서리면 줄인다. 거리가 같으면 두 끝이 반씩 맡는다.
    const double share = (1.0 - preset.cornerRounding) * (before == after ? 0.5 : 1.0);
    const double startShare = before <= after ? share : 0.0;
    const double endShare = after <= before ? share : 0.0;
    const auto rounded = [&](int32 side) noexcept {
        const double factor = 1.0 - (line.Crosses(start, side) ? startShare : 0.0) -
                              (line.Crosses(end, side) ? endShare : 0.0);
        return math::Clamp(factor, 0.0, 1.0);
    };
    weights.first *= rounded(across + 1);
    weights.second *= rounded(across - 2);
    return weights;
}

struct Diagonal {
    int32 length = 0;
    // 끝을 못 찾고 걸음 수를 다 썼다. 끝 무늬를 읽지 않는다.
    bool open = false;
};

// 첫 걸음부터 센 대각선 위 texel 수다. onLine(k)은 k번째 걸음(1부터)의 texel이 선 위인가다.
template <class OnLine>
Diagonal MeasureDiagonal(int32 steps, const OnLine& onLine) noexcept {
    Diagonal result;
    while (onLine(result.length + 1)) {
        if (result.length == steps - 1) {
            result.open = true;
            break;
        }

        ++result.length;
    }

    return result;
}

Pair DiagonalArea(Span<const uint8> area, int32 before, int32 after, int32 firstCell,
                  int32 secondCell) noexcept {
    return AreaTexel(area, DiagonalLeft + firstCell * DiagonalCell + before,
                     secondCell * DiagonalCell + after);
}

Pair DiagonalWeights(const SmaaEdgeMap& edges, const render::SmaaPreset& preset,
                     Span<const uint8> area, int32 x, int32 y) noexcept {
    const auto corner = [&](int32 column, int32 row) noexcept {
        return edges.Left(column, row) && edges.Top(column, row);
    };
    const auto stair = [&](int32 column, int32 row) noexcept {
        return edges.Top(column, row) && edges.Left(column + 1, row);
    };
    const auto cell = [](bool two, bool one) noexcept { return (two ? 2 : 0) + (one ? 1 : 0); };
    const int32 steps = preset.diagonalSteps;
    Pair weights;
    // 왼쪽 아래에서 오른쪽 위로 가는 대각선이다.
    Diagonal low;
    int32 lowDistance = 0;
    if (edges.Left(x, y)) {
        low = MeasureDiagonal(steps, [&](int32 k) noexcept { return corner(x - k, y + k); });
        const int32 last = low.length + 1;
        lowDistance = low.length + (edges.Top(x - last, y + last) ? 1 : 0);
    }

    Diagonal high = MeasureDiagonal(steps, [&](int32 k) noexcept { return corner(x + k, y - k); });
    if (lowDistance + high.length > 2) {
        const int32 lowCell = low.open ? 0
                                       : cell(edges.Top(x - lowDistance - 1, y + lowDistance),
                                              edges.Left(x - lowDistance, y + lowDistance));
        const int32 highCell = high.open
                                   ? 0
                                   : cell(edges.Top(x + high.length + 1, y - high.length),
                                          edges.Left(x + high.length + 1, y - high.length - 1));
        const Pair found = DiagonalArea(area, lowDistance, high.length, lowCell, highCell);
        weights.first += found.first;
        weights.second += found.second;
    }

    // 왼쪽 위에서 오른쪽 아래로 가는 대각선이다. 두 몫의 자리가 바뀐다.
    low = MeasureDiagonal(steps, [&](int32 k) noexcept { return stair(x - k, y - k); });
    high = Diagonal{};
    int32 highDistance = 0;
    if (edges.Left(x + 1, y)) {
        high = MeasureDiagonal(steps, [&](int32 k) noexcept { return stair(x + k, y + k); });
        const int32 last = high.length + 1;
        highDistance = high.length + (edges.Top(x + last, y + last) ? 1 : 0);
    }

    if (low.length + highDistance > 2) {
        const int32 lowX = x - low.length;
        const int32 lowY = y - low.length;
        const int32 highX = x + highDistance;
        const int32 highY = y + highDistance;
        const int32 lowCell =
            low.open ? 0 : cell(edges.Top(lowX - 1, lowY), edges.Left(lowX, lowY - 1));
        const int32 highCell =
            high.open ? 0 : cell(edges.Top(highX + 1, highY), edges.Left(highX + 1, highY));
        const Pair found = DiagonalArea(area, low.length, highDistance, lowCell, highCell);
        weights.first += found.second;
        weights.second += found.first;
    }

    return weights;
}

} // namespace

bool SmaaEdgeMap::Left(int32 x, int32 y) const noexcept {
    const int32 column = math::Clamp(x, 0, width - 1);
    const int32 row = math::Clamp(y, 0, height - 1);
    return bytes[(static_cast<usize>(row) * width + column) * 2] > 127;
}

bool SmaaEdgeMap::Top(int32 x, int32 y) const noexcept {
    const int32 column = math::Clamp(x, 0, width - 1);
    const int32 row = math::Clamp(y, 0, height - 1);
    return bytes[(static_cast<usize>(row) * width + column) * 2 + 1] > 127;
}

void SmaaReferenceWeights(const SmaaEdgeMap& edges, const render::SmaaPreset& preset,
                          Span<const uint8> area, int32 x, int32 y, double (&weights)[4]) noexcept {
    for (double& weight : weights) {
        weight = 0.0;
    }

    bool vertical = edges.Left(x, y);
    if (edges.Top(x, y)) {
        Pair found;
        if (preset.diagonalSteps > 0) {
            found = DiagonalWeights(edges, preset, area, x, y);
        }

        if (found.first + found.second == 0.0) {
            found = LineWeights(LineView{edges, true}, preset, area, x, y);
        } else {
            vertical = false;
        }

        weights[0] = found.first;
        weights[1] = found.second;
    }

    if (vertical) {
        const Pair found = LineWeights(LineView{edges, false}, preset, area, y, x);
        weights[2] = found.first;
        weights[3] = found.second;
    }
}

} // namespace sandbox
