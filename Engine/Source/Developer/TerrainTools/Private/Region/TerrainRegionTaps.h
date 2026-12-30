#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 격자의 한 자리를 섞는 네 칸과 그 몫이다(TerrainRegionCopy, TerrainRegionPaste). 격자 밖의 칸은
// 들지 않으므로 몫의 합이 1보다 작을 수 있다.
struct TerrainRegionTaps {
    static constexpr usize MaxCount = 4;

    // 정수에 이만큼 가까운 자리는 그 칸 하나로 본다. World 좌표를 거친 오차가 옆 칸을 섞지 않게
    // 한다.
    static constexpr double Tolerance = 1.0e-5;

    IntVec2 cells[MaxCount];
    double weights[MaxCount] = {};
    usize count = 0;

    // grid는 max를 들이지 않는다.
    static TerrainRegionTaps At(const Vec2d& place, const IntRect& grid) noexcept {
        TerrainRegionTaps taps;
        const bool isNear = place.x > static_cast<double>(grid.min.x) - 1.0 &&
                            place.y > static_cast<double>(grid.min.y) - 1.0 &&
                            place.x < static_cast<double>(grid.max.x) &&
                            place.y < static_cast<double>(grid.max.y);
        if (!isNear) {
            return taps;
        }

        const Axis x(place.x);
        const Axis y(place.y);
        for (int32 row = 0; row < 2; ++row) {
            for (int32 column = 0; column < 2; ++column) {
                const double weight = x.parts[column] * y.parts[row];
                const IntVec2 cell(x.first + column, y.first + row);
                if (weight > 0.0 && grid.Contains(cell)) {
                    taps.cells[taps.count] = cell;
                    taps.weights[taps.count] = weight;
                    ++taps.count;
                }
            }
        }

        return taps;
    }

private:
    struct Axis {
        explicit Axis(double place) noexcept {
            const double nearest = math::Floor(place + 0.5);
            const double held = math::Abs(place - nearest) <= Tolerance ? nearest : place;
            const double low = math::Floor(held);
            first = static_cast<int32>(low);
            parts[1] = held - low;
            parts[0] = 1.0 - parts[1];
        }

        int32 first = 0;
        double parts[2] = {};
    };
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
