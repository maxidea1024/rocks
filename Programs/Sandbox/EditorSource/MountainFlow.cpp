#include "MountainFlow.h"

#include "MountainNoise.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

namespace sandbox::mountain {

using namespace rocks;

namespace {

// 채운 웅덩이의 바닥이 물길 쪽으로 내려가는 한 칸의 높이(m)다. 높이 1000 m의 float 간격보다 크다.
constexpr float FlowFillStep = 0.001f;

// 이웃을 고를 때 기울기에 곱하는 난수의 범위다. 격자 방향으로만 흐르는 곧은 물길을 흩뜨린다.
constexpr float FlowJitterBase = 0.6f;
constexpr float FlowJitterRange = 0.8f;
constexpr uint32 FlowJitterSeed = 77;
constexpr uint32 FlowJitterShift = 8;
constexpr float FlowJitterScale = 1.0f / 16777216.0f;

// 두 정점 사이의 난수다. 순서를 바꿔도 같다.
float FlowJitter(int32 a, int32 b) noexcept {
    const uint32 bits = HashCell(math::Min(a, b), math::Max(a, b), FlowJitterSeed);
    return FlowJitterBase +
           FlowJitterRange * (static_cast<float>(bits >> FlowJitterShift) * FlowJitterScale);
}

} // namespace

MountainFlow::MountainFlow(Allocator& allocator) noexcept
    : open_(allocator), filled_(allocator), visited_(allocator), order_(allocator),
      receivers_(allocator), lengths_(allocator), areas_(allocator) {
}

Result<void> MountainFlow::Prepare(const MountainGrid& grid, Span<const float> heights) noexcept {
    const usize count = grid.Count();
    open_.Clear();
    order_.Clear();
    if (auto reserved = order_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (Array<float>* values : {&filled_, &lengths_, &areas_}) {
        if (auto sized = values->TryResize(count); !sized) {
            return sized;
        }
    }

    if (auto sized = visited_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = receivers_.TryResize(count); !sized) {
        return sized;
    }

    for (usize index = 0; index < count; ++index) {
        filled_[index] = heights[index];
        visited_[index] = 0;
        receivers_[index] = NoReceiver;
        lengths_[index] = grid.cell;
        areas_[index] = grid.cell * grid.cell;
    }

    return Result<void>::Success();
}

Result<void> MountainFlow::Fill(const MountainGrid& grid) noexcept {
    const auto visit = [&](int32 vertex) noexcept -> Result<void> {
        const auto index = static_cast<usize>(vertex);
        if (visited_[index] != 0) {
            return Result<void>::Success();
        }

        visited_[index] = 1;
        return open_.Push(filled_[index], vertex);
    };

    for (int32 step = 0; step < grid.size; ++step) {
        const int32 edges[] = {grid.IndexOf(step, 0), grid.IndexOf(step, grid.size - 1),
                               grid.IndexOf(0, step), grid.IndexOf(grid.size - 1, step)};
        for (const int32 edge : edges) {
            if (auto pushed = visit(edge); !pushed) {
                return pushed;
            }
        }
    }

    while (!open_.IsEmpty()) {
        const int32 vertex = open_.Pop();
        if (auto pushed = order_.TryPushBack(vertex); !pushed) {
            return pushed;
        }

        const float level = filled_[static_cast<usize>(vertex)];
        const int32 x = vertex % grid.size;
        const int32 y = vertex / grid.size;
        for (const MountainNeighbor& neighbor : MountainNeighbors) {
            if (!grid.Contains(x + neighbor.dx, y + neighbor.dy)) {
                continue;
            }

            const int32 next = grid.IndexOf(x + neighbor.dx, y + neighbor.dy);
            const auto index = static_cast<usize>(next);
            if (visited_[index] == 0 && filled_[index] <= level) {
                // 웅덩이 안이다. 넘치는 쪽으로 물이 흐른다.
                filled_[index] = level + FlowFillStep;
                receivers_[index] = vertex;
                lengths_[index] = neighbor.distance * grid.cell;
            }

            if (auto pushed = visit(next); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

void MountainFlow::ChooseReceivers(const MountainGrid& grid) noexcept {
    for (int32 y = 1; y < grid.size - 1; ++y) {
        for (int32 x = 1; x < grid.size - 1; ++x) {
            const int32 vertex = grid.IndexOf(x, y);
            const auto index = static_cast<usize>(vertex);
            if (receivers_[index] != NoReceiver) {
                continue;
            }

            float steepest = 0.0f;
            for (const MountainNeighbor& neighbor : MountainNeighbors) {
                const int32 next = grid.IndexOf(x + neighbor.dx, y + neighbor.dy);
                const float slope = (filled_[index] - filled_[static_cast<usize>(next)]) /
                                    neighbor.distance * FlowJitter(vertex, next);
                if (slope > steepest) {
                    steepest = slope;
                    receivers_[index] = next;
                    lengths_[index] = neighbor.distance * grid.cell;
                }
            }
        }
    }
}

void MountainFlow::Accumulate() noexcept {
    for (usize step = order_.Size(); step-- > 0;) {
        const auto index = static_cast<usize>(order_[step]);
        if (receivers_[index] != NoReceiver) {
            areas_[static_cast<usize>(receivers_[index])] += areas_[index];
        }
    }
}

Result<void> MountainFlow::Route(const MountainGrid& grid, Span<const float> heights) noexcept {
    if (auto prepared = Prepare(grid, heights); !prepared) {
        return prepared;
    }

    if (auto filled = Fill(grid); !filled) {
        return filled;
    }

    ChooseReceivers(grid);
    Accumulate();
    return Result<void>::Success();
}

} // namespace sandbox::mountain
