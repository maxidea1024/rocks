#include "BakeSurfaceNeighbors.h"

#include "BakeSurfaceTexel.h"

#include <Core/Math/Float16.h>
#include <IgnisCore/Scene/BakeSurfaceChannelInfo.h>
#include <Platform/FloatingPointEnvironment.h>

// 이웃 채우기(Docs/Design/Ignis 14.9.5절 "이웃 채우기"·14.9.9절).
namespace rocks::bake_surface {

namespace {

namespace bake_surface_neighbors {

// 이번 겹에 채울 texel의 표시다(겹 안에서만 쓴다 — 아직 읽지 않는다).
constexpr uint32 QueuedOwner = FilledBakeTexelOwner - 1;

bool IsFilled(uint32 owner) noexcept {
    return owner != NoBakeTexelOwner && owner != QueuedOwner;
}

// texel의 8-이웃 번호를 행 우선으로 돌며 visit을 부른다(격자 안만).
template <typename Visit>
void ForEachNeighbor(uint32 side, uint32 texel, Visit&& visit) noexcept {
    const uint32 x = texel % side;
    const uint32 y = texel / side;
    const uint32 firstX = x > 0 ? x - 1 : 0;
    const uint32 firstY = y > 0 ? y - 1 : 0;
    const uint32 lastX = x + 1 < side ? x + 1 : x;
    const uint32 lastY = y + 1 < side ? y + 1 : y;
    for (uint32 row = firstY; row <= lastY; ++row) {
        for (uint32 column = firstX; column <= lastX; ++column) {
            const uint32 neighbor = row * side + column;
            if (neighbor != texel) {
                visit(neighbor);
            }
        }
    }
}

// 빈 texel에 찬 이웃 값의 평균을 쓴다. 찬 이웃이 하나 이상이다.
void Average(const BakeSurfaceGrid& grid, uint32 texel, BakeSurfaceImage& image) noexcept {
    constexpr uint32 MaxComponents = 3;
    float sums[MaxComponents] = {};
    uint32 count = 0;
    ForEachNeighbor(grid.side, texel, [&](uint32 neighbor) noexcept {
        if (!IsFilled(grid.owners[neighbor])) {
            return;
        }

        const uint16* bits = image.values.Data() + static_cast<usize>(neighbor) * image.components;
        for (uint32 component = 0; component < image.components; ++component) {
            sums[component] += Float16::FromBits(bits[component]).ToFloat();
        }

        ++count;
    });

    uint16* out = image.values.Data() + static_cast<usize>(texel) * image.components;
    for (uint32 component = 0; component < image.components; ++component) {
        out[component] = StoredBakeChannelValue(sums[component] / static_cast<float>(count));
    }
}

struct Fill {
    BakeSurfaceGrid& grid;
    BakeSurfaceChannels& channels;
    // 이번 겹과 다음 겹에 채울 texel이다.
    Array<uint32> layer;
    Array<uint32> next;
    ErrorCode error = ErrorCode::None;

    void Queue(uint32 texel, Array<uint32>& out) noexcept {
        if (auto pushed = out.TryPushBack(texel); !pushed) {
            error = pushed.Error();
            return;
        }

        grid.owners[texel] = QueuedOwner;
    }

    // 찬 texel 옆의 빈 texel을 첫 겹에 넣는다.
    void QueueFirstLayer() noexcept {
        const uint32 count = grid.side * grid.side;
        for (uint32 texel = 0; texel < count && error == ErrorCode::None; ++texel) {
            if (grid.owners[texel] != NoBakeTexelOwner) {
                continue;
            }

            bool beside = false;
            ForEachNeighbor(grid.side, texel, [&](uint32 neighbor) noexcept {
                beside = beside || IsFilled(grid.owners[neighbor]);
            });
            if (beside) {
                Queue(texel, layer);
            }
        }
    }

    // 이번 겹을 채운다. 표시는 값을 모두 쓴 뒤 바꾸므로 같은 겹의 값을 읽지 않는다.
    void FillLayer() noexcept {
        for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
            BakeSurfaceImage& image = channels.*info.image;
            if (!image.IsPresent() || image.size != grid.side) {
                continue;
            }

            for (const uint32 texel : layer) {
                Average(grid, texel, image);
            }
        }

        for (const uint32 texel : layer) {
            grid.owners[texel] = FilledBakeTexelOwner;
        }
    }

    void QueueNextLayer() noexcept {
        next.Clear();
        for (const uint32 texel : layer) {
            ForEachNeighbor(grid.side, texel, [&](uint32 neighbor) noexcept {
                if (error == ErrorCode::None && grid.owners[neighbor] == NoBakeTexelOwner) {
                    Queue(neighbor, next);
                }
            });
        }

        Array<uint32> done(Move(layer));
        layer = Move(next);
        next = Move(done);
    }

    void Run() noexcept {
        QueueFirstLayer();
        for (uint32 index = 0; index < BakeSurfaceFillLayers && error == ErrorCode::None; ++index) {
            FillLayer();
            if (index + 1 < BakeSurfaceFillLayers) {
                QueueNextLayer();
            }
        }
    }
};

} // namespace bake_surface_neighbors

} // namespace

Result<void> FillBakeSurfaceNeighbors(Allocator& allocator, BakeSurfaceGrid& grid,
                                      BakeSurfaceChannels& channels) noexcept {
    bake_surface_neighbors::Fill fill{grid, channels, Array<uint32>(allocator),
                                      Array<uint32>(allocator), ErrorCode::None};
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept { static_cast<bake_surface_neighbors::Fill*>(context)->Run(); },
        &fill);
    return fill.error == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(fill.error);
}

} // namespace rocks::bake_surface
