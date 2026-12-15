// weightmap channel 배치(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 6 — UE 가져오기 규칙,
// LandscapeEdit.cpp:3317–3323·3428–3530).
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/RenderData/TerrainWeightmapLayout.h>

namespace rocks {

namespace {

constexpr int32 LayoutChannelCount = TerrainWeightmapTexture::ChannelCount;
constexpr int32 LayoutNoTexture = -1;

// UE IsLayerAllZero: 평면의 weight가 모두 0인가.
bool LayoutIsLayerAllZero(Span<const uint8> plane) noexcept {
    for (const uint8 weight : plane) {
        if (weight != 0) {
            return false;
        }
    }

    return true;
}

bool LayoutIsCoordinateInRange(IntVec2 coordinate) noexcept {
    return coordinate.x >= 0 && coordinate.y >= 0 &&
           coordinate.x < TerrainSizing::MaxComponentsPerSide &&
           coordinate.y < TerrainSizing::MaxComponentsPerSide;
}

// 행 우선(y 바깥, x 안) 순서다.
bool LayoutRowMajorLess(IntVec2 left, IntVec2 right) noexcept {
    if (left.y != right.y) {
        return left.y < right.y;
    }

    return left.x < right.x;
}

int64 LayoutDistanceSquared(IntVec2 left, IntVec2 right) noexcept {
    const int64 deltaX = static_cast<int64>(left.x) - right.x;
    const int64 deltaY = static_cast<int64>(left.y) - right.y;
    return deltaX * deltaX + deltaY * deltaY;
}

// 다 차지 않은 텍스처를 만든 component 좌표 칸에 둔 격자(2.4절 규칙 6). component는 마지막
// 걸음에서만 덜 찬 텍스처를 만들므로 칸마다 많아야 하나다. 격자는 묶음 좌표의 경계 상자만 덮는다.
struct LayoutOpenGrid {
    IntVec2 origin;
    int32 width = 0;
    int32 height = 0;
    Array<int32> cells{TerrainAllocator()};
    // 쓴 channel 수(1 – 3)별 열린 텍스처 수. 맞는 텍스처가 없으면 찾지 않는다.
    int32 countByUsed[LayoutChannelCount] = {};
};

Result<void> LayoutOpenGridInit(LayoutOpenGrid& grid,
                                Span<const TerrainWeightmapComponentLayers> components) noexcept {
    if (components.Size() == 0) {
        return Result<void>::Success();
    }

    IntVec2 minimum = components[0].coordinate;
    IntVec2 maximum = components[0].coordinate;
    for (const TerrainWeightmapComponentLayers& component : components) {
        minimum.x = math::Min(minimum.x, component.coordinate.x);
        minimum.y = math::Min(minimum.y, component.coordinate.y);
        maximum.x = math::Max(maximum.x, component.coordinate.x);
        maximum.y = math::Max(maximum.y, component.coordinate.y);
    }

    grid.origin = minimum;
    grid.width = maximum.x - minimum.x + 1;
    grid.height = maximum.y - minimum.y + 1;
    const usize cellCount = static_cast<usize>(grid.width) * static_cast<usize>(grid.height);
    if (auto resized = grid.cells.TryResize(cellCount); !resized) {
        return Result<void>::Failure(resized.Error());
    }

    for (int32& cell : grid.cells) {
        cell = LayoutNoTexture;
    }

    return Result<void>::Success();
}

int32& LayoutOpenGridCell(LayoutOpenGrid& grid, int32 localX, int32 localY) noexcept {
    return grid.cells[static_cast<usize>(localY) * static_cast<usize>(grid.width) +
                      static_cast<usize>(localX)];
}

// 격자 칸 하나를 후보로 본다: (쓴 channel 수 + r ≤ 4)이고 거리 제곱이 더 작거나, 같으면 번호가
// 작은 텍스처를 고른다(UE는 번호 순으로 돌며 더 작을 때만 바꾼다).
void LayoutOpenGridConsider(LayoutOpenGrid& grid, Span<const TerrainWeightmapTexture> textures,
                            int32 localX, int32 localY, IntVec2 coordinate, int32 remaining,
                            int32& best, int64& bestDistance) noexcept {
    const int32 textureIndex = LayoutOpenGridCell(grid, localX, localY);
    if (textureIndex == LayoutNoTexture) {
        return;
    }

    const TerrainWeightmapTexture& texture = textures[static_cast<usize>(textureIndex)];
    if (texture.channelsInUse + remaining > LayoutChannelCount) {
        return;
    }

    const int64 distance = LayoutDistanceSquared(texture.creatorCoordinate, coordinate);
    if (best == LayoutNoTexture || distance < bestDistance ||
        (distance == bestDistance && textureIndex < best)) {
        best = textureIndex;
        bestDistance = distance;
    }
}

// UE: 남은 수가 4보다 작을 때 들어가는 텍스처 중 거리 제곱이 가장 작은 것(같으면 먼저 만든 것 —
// 번호가 작은 것). 지금 좌표에서 Chebyshev 고리 k를 넓혀 가며 찾고, 고리 k의 거리 제곱은 k²
// 이상이므로 k² > 찾은 최소이면 멈춘다. 없으면 LayoutNoTexture다.
int32 LayoutOpenGridFind(LayoutOpenGrid& grid, Span<const TerrainWeightmapTexture> textures,
                         IntVec2 coordinate, int32 remaining) noexcept {
    int32 eligible = 0;
    for (int32 used = 1; used + remaining <= LayoutChannelCount; ++used) {
        eligible += grid.countByUsed[used];
    }

    if (eligible == 0) {
        return LayoutNoTexture;
    }

    const int32 centerX = coordinate.x - grid.origin.x;
    const int32 centerY = coordinate.y - grid.origin.y;
    const int32 maxRadius = math::Max(math::Max(centerX, grid.width - 1 - centerX),
                                      math::Max(centerY, grid.height - 1 - centerY));
    int32 best = LayoutNoTexture;
    int64 bestDistance = 0;
    for (int32 radius = 0; radius <= maxRadius; ++radius) {
        const int64 ringDistance = static_cast<int64>(radius) * radius;
        if (best != LayoutNoTexture && ringDistance > bestDistance) {
            break;
        }

        if (radius == 0) {
            LayoutOpenGridConsider(grid, textures, centerX, centerY, coordinate, remaining, best,
                                   bestDistance);
            continue;
        }

        // 위·아래 행(모서리 포함), 그다음 왼쪽·오른쪽 열(모서리 뺌).
        const int32 rowFirst = math::Max(centerX - radius, 0);
        const int32 rowLast = math::Min(centerX + radius, grid.width - 1);
        const int32 rows[] = {centerY - radius, centerY + radius};
        for (const int32 row : rows) {
            if (row < 0 || row >= grid.height) {
                continue;
            }

            for (int32 localX = rowFirst; localX <= rowLast; ++localX) {
                LayoutOpenGridConsider(grid, textures, localX, row, coordinate, remaining, best,
                                       bestDistance);
            }
        }

        const int32 columnFirst = math::Max(centerY - radius + 1, 0);
        const int32 columnLast = math::Min(centerY + radius - 1, grid.height - 1);
        const int32 columns[] = {centerX - radius, centerX + radius};
        for (const int32 column : columns) {
            if (column < 0 || column >= grid.width) {
                continue;
            }

            for (int32 localY = columnFirst; localY <= columnLast; ++localY) {
                LayoutOpenGridConsider(grid, textures, column, localY, coordinate, remaining, best,
                                       bestDistance);
            }
        }
    }

    return best;
}

// 텍스처의 쓴 channel 수가 usedBefore에서 바뀐 뒤 격자와 개수를 맞춘다. 새 텍스처는
// usedBefore = 0이다. 다 차면 격자에서 뺀다.
void LayoutOpenGridUpdate(LayoutOpenGrid& grid, const TerrainWeightmapTexture& texture,
                          int32 textureIndex, int32 usedBefore) noexcept {
    int32& cell = LayoutOpenGridCell(grid, texture.creatorCoordinate.x - grid.origin.x,
                                     texture.creatorCoordinate.y - grid.origin.y);
    if (usedBefore > 0) {
        ROCKS_ASSERT(cell == textureIndex);
        --grid.countByUsed[usedBefore];
    } else {
        // 좌표가 겹치지 않고 덜 찬 텍스처는 마지막 걸음에서만 생기므로 칸이 비어 있다.
        ROCKS_ASSERT(cell == LayoutNoTexture);
    }

    if (texture.channelsInUse < LayoutChannelCount) {
        cell = textureIndex;
        ++grid.countByUsed[texture.channelsInUse];
    } else {
        cell = LayoutNoTexture;
    }
}

Result<void> LayoutValidateInputs(const TerrainComponentTexels& texels,
                                  Span<const TerrainWeightmapComponentLayers> components) noexcept {
    if (texels.MipCount() < 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize vertexCount = texels.VertexCount();
    for (const TerrainWeightmapComponentLayers& component : components) {
        if (!LayoutIsCoordinateInRange(component.coordinate)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const Span<const uint8>& plane : component.layers) {
            if (plane.Size() != vertexCount) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<TerrainWeightmapLayout>
TerrainWeightmapLayout::Create(const TerrainComponentTexels& texels,
                               Span<const TerrainWeightmapComponentLayers> components) noexcept {
    using LayoutResult = Result<TerrainWeightmapLayout>;
    if (auto valid = LayoutValidateInputs(texels, components); !valid) {
        return LayoutResult::Failure(valid.Error());
    }

    // 좌표가 0 – 255이므로 같은 좌표가 없으면 component는 256²개를 넘지 않는다.
    const usize componentCount = components.Size();
    Array<int32> order(TerrainAllocator());
    if (auto resized = order.TryResize(componentCount); !resized) {
        return LayoutResult::Failure(resized.Error());
    }

    for (usize index = 0; index < componentCount; ++index) {
        order[index] = static_cast<int32>(index);
    }

    order.Sort([components](int32 left, int32 right) noexcept {
        return LayoutRowMajorLess(components[static_cast<usize>(left)].coordinate,
                                  components[static_cast<usize>(right)].coordinate);
    });

    for (usize index = 1; index < componentCount; ++index) {
        if (components[static_cast<usize>(order[index - 1])].coordinate ==
            components[static_cast<usize>(order[index])].coordinate) {
            return LayoutResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    TerrainWeightmapLayout layout;
    if (auto resized = layout.components_.TryResize(componentCount); !resized) {
        return LayoutResult::Failure(resized.Error());
    }

    LayoutOpenGrid openGrid;
    if (auto initialized = LayoutOpenGridInit(openGrid, components); !initialized) {
        return LayoutResult::Failure(initialized.Error());
    }

    for (const int32 componentIndex : order) {
        const TerrainWeightmapComponentLayers& input =
            components[static_cast<usize>(componentIndex)];
        TerrainWeightmapComponentLayout& output =
            layout.components_[static_cast<usize>(componentIndex)];
        // UE: 전부 0인 layer를 빼고 남은 layer를 입력 순서로 놓는다.
        for (usize layerIndex = 0; layerIndex < input.layers.Size(); ++layerIndex) {
            if (LayoutIsLayerAllZero(input.layers[layerIndex])) {
                continue;
            }

            TerrainWeightmapLayerChannel layer;
            layer.layerIndex = static_cast<int32>(layerIndex);
            if (auto pushed = output.layers.TryPushBack(layer); !pushed) {
                return LayoutResult::Failure(pushed.Error());
            }
        }

        const int32 layerCount = static_cast<int32>(output.layers.Size());
        int32 placed = 0;
        while (placed < layerCount) {
            const int32 remaining = layerCount - placed;
            int32 textureIndex = LayoutNoTexture;
            if (remaining < LayoutChannelCount) {
                textureIndex = LayoutOpenGridFind(openGrid, layout.textures_.View(),
                                                  input.coordinate, remaining);
            }

            int32 take = remaining;
            if (textureIndex == LayoutNoTexture) {
                take = math::Min(remaining, LayoutChannelCount);
                TerrainWeightmapTexture texture;
                texture.creatorCoordinate = input.coordinate;
                textureIndex = static_cast<int32>(layout.textures_.Size());
                if (auto pushed = layout.textures_.TryPushBack(texture); !pushed) {
                    return LayoutResult::Failure(pushed.Error());
                }
            }

            const int32 ownTextureIndex = static_cast<int32>(output.textures.Size());
            if (auto pushed = output.textures.TryPushBack(textureIndex); !pushed) {
                return LayoutResult::Failure(pushed.Error());
            }

            TerrainWeightmapTexture& texture = layout.textures_[static_cast<usize>(textureIndex)];
            const int32 usedBefore = texture.channelsInUse;
            for (int32 offset = 0; offset < take; ++offset) {
                TerrainWeightmapLayerChannel& layer =
                    output.layers[static_cast<usize>(placed + offset)];
                layer.textureIndex = ownTextureIndex;
                layer.channel = texture.channelsInUse;
                TerrainWeightmapChannelOwner& owner =
                    texture.channels[static_cast<usize>(texture.channelsInUse)];
                owner.componentIndex = componentIndex;
                owner.layerIndex = layer.layerIndex;
                ++texture.channelsInUse;
            }

            LayoutOpenGridUpdate(openGrid, texture, textureIndex, usedBefore);
            placed += take;
        }
    }

    return LayoutResult::Success(Move(layout));
}

} // namespace rocks
