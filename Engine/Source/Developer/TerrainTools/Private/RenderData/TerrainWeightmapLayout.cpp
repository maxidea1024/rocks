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

// UE: 남은 수가 4보다 작을 때 다 차지 않은 텍스처 중 거리 제곱이 가장 작은 것(같으면 먼저 만든
// 것 — 번호가 작은 것). 없으면 LayoutNoTexture다.
int32 LayoutFindSharedTexture(Span<const TerrainWeightmapTexture> textures,
                              Span<const int32> openTextures, IntVec2 coordinate,
                              int32 remaining) noexcept {
    int32 best = LayoutNoTexture;
    int64 bestDistance = 0;
    for (const int32 textureIndex : openTextures) {
        const TerrainWeightmapTexture& texture = textures[static_cast<usize>(textureIndex)];
        if (texture.channelsInUse + remaining > LayoutChannelCount) {
            continue;
        }

        const int64 distance = LayoutDistanceSquared(texture.creatorCoordinate, coordinate);
        if (best == LayoutNoTexture || distance < bestDistance ||
            (distance == bestDistance && textureIndex < best)) {
            best = textureIndex;
            bestDistance = distance;
        }
    }

    return best;
}

// 다 찬 텍스처를 후보 목록에서 뺀다(순서는 결과에 영향이 없다 — 번호로 같은 거리를 가른다).
void LayoutRemoveFullTexture(Span<const TerrainWeightmapTexture> textures,
                             Array<int32>& openTextures, int32 textureIndex) noexcept {
    if (textures[static_cast<usize>(textureIndex)].channelsInUse < LayoutChannelCount) {
        return;
    }

    for (usize index = 0; index < openTextures.Size(); ++index) {
        if (openTextures[index] == textureIndex) {
            // 줄이기만 하므로 실패하지 않는다.
            const bool removed = static_cast<bool>(openTextures.TryRemoveAtSwap(index));
            ROCKS_ASSERT(removed);
            return;
        }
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
        const IntVec2 previous = components[static_cast<usize>(order[index - 1])].coordinate;
        const IntVec2 current = components[static_cast<usize>(order[index])].coordinate;
        if (previous.x == current.x && previous.y == current.y) {
            return LayoutResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    TerrainWeightmapLayout layout;
    if (auto resized = layout.components_.TryResize(componentCount); !resized) {
        return LayoutResult::Failure(resized.Error());
    }

    Array<int32> openTextures(TerrainAllocator());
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
                textureIndex = LayoutFindSharedTexture(layout.textures_.View(), openTextures.View(),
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

                if (auto pushed = openTextures.TryPushBack(textureIndex); !pushed) {
                    return LayoutResult::Failure(pushed.Error());
                }
            }

            const int32 ownTextureIndex = static_cast<int32>(output.textures.Size());
            if (auto pushed = output.textures.TryPushBack(textureIndex); !pushed) {
                return LayoutResult::Failure(pushed.Error());
            }

            TerrainWeightmapTexture& texture = layout.textures_[static_cast<usize>(textureIndex)];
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

            LayoutRemoveFullTexture(layout.textures_.View(), openTextures, textureIndex);
            placed += take;
        }
    }

    return LayoutResult::Success(Move(layout));
}

} // namespace rocks
