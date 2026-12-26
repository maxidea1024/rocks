#include "TerrainMergedGrid.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace sandbox {

using namespace rocks;

TerrainMergedGrid::TerrainMergedGrid(Allocator& allocator) noexcept
    : allocator_(allocator), heights_(allocator), weights_(allocator) {
}

Result<void> TerrainMergedGrid::Gather(World& world, const Guid& terrainGuid,
                                       Span<const AssetId> layers) noexcept {
    const auto* terrains = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = terrains != nullptr ? terrains->FindInfo(terrainGuid) : nullptr;
    Array<ObjectHandle> components(allocator_);
    IntVec2 minimum;
    IntVec2 maximum;
    if (info == nullptr || !info->ComponentBounds(minimum, maximum)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    auto quads = world.With<TerrainComponent>(
        components[0], [](TerrainComponent& value) noexcept { return value.componentSizeQuads; });
    if (!quads) {
        return Result<void>::Failure(quads.Error());
    }

    const int32 componentQuads = quads.Value();
    const IntVec2 origin(minimum.x * componentQuads, minimum.y * componentQuads);
    size_ = IntVec2((maximum.x - minimum.x + 1) * componentQuads + 1,
                    (maximum.y - minimum.y + 1) * componentQuads + 1);
    const usize count = static_cast<usize>(size_.x) * static_cast<usize>(size_.y);
    Array<uint8> written(allocator_);
    Array<uint8> normals(allocator_);
    if (auto sized = heights_.TryResize(count); !sized) {
        return sized;
    }

    for (uint16& height : heights_) {
        height = 0;
    }

    struct Plane {
        Array<uint8>& bytes;
        usize count;
    };
    Plane planes[] = {{weights_, count * layers.Size()}, {written, count}, {normals, count * 2}};
    for (Plane& plane : planes) {
        if (auto sized = plane.bytes.TryResize(plane.count); !sized) {
            return sized;
        }

        for (uint8& value : plane.bytes) {
            value = 0;
        }
    }

    seamMismatches_ = 0;
    const int32 side = componentQuads + 1;
    const auto sideCount = static_cast<usize>(side) * static_cast<usize>(side);
    for (const ObjectHandle component : components) {
        auto gathered = world.With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept -> Result<void> {
                const TerrainComponentEditData* edit = value.EditData();
                if (edit == nullptr || edit->merged.heights.Size() != sideCount ||
                    edit->merged.normalX.Size() != sideCount ||
                    edit->merged.normalY.Size() != sideCount) {
                    return Result<void>::Failure(ErrorCode::NotReady);
                }

                const TerrainMergedData& merged = edit->merged;
                for (int32 y = 0; y < side; ++y) {
                    for (int32 x = 0; x < side; ++x) {
                        const usize from = static_cast<usize>(y) * static_cast<usize>(side) +
                                           static_cast<usize>(x);
                        const usize to = IndexOf(value.sectionBase.x - origin.x + x,
                                                 value.sectionBase.y - origin.y + y);
                        const bool shared = written[to] != 0;
                        bool same = heights_[to] == merged.heights[from] &&
                                    normals[to * 2] == merged.normalX[from] &&
                                    normals[to * 2 + 1] == merged.normalY[from];
                        heights_[to] = merged.heights[from];
                        normals[to * 2] = merged.normalX[from];
                        normals[to * 2 + 1] = merged.normalY[from];
                        for (usize layer = 0; layer < layers.Size(); ++layer) {
                            uint8 weight = 0;
                            for (const TerrainMergedWeights& plane : merged.weights) {
                                if (plane.layerInfo == layers[layer]) {
                                    weight = plane.weights[from];
                                    break;
                                }
                            }

                            uint8& kept = weights_[layer * count + to];
                            same &= kept == weight;
                            kept = weight;
                        }

                        if (shared && !same) {
                            ++seamMismatches_;
                        }

                        written[to] = 1;
                    }
                }

                return Result<void>::Success();
            });
        if (!gathered) {
            return gathered;
        }
    }

    return Result<void>::Success();
}

double TerrainMergedGrid::SampleWeight(usize layer, double x, double y) const noexcept {
    const double limitedX = math::Clamp(x, 0.0, static_cast<double>(size_.x - 1));
    const double limitedY = math::Clamp(y, 0.0, static_cast<double>(size_.y - 1));
    const int32 left = math::Min(static_cast<int32>(limitedX), size_.x - 2);
    const int32 top = math::Min(static_cast<int32>(limitedY), size_.y - 2);
    const auto at = [&](int32 column, int32 row) noexcept {
        return static_cast<double>(Weight(layer, IndexOf(column, row)));
    };
    const double upper = math::Lerp(at(left, top), at(left + 1, top), limitedX - left);
    const double lower = math::Lerp(at(left, top + 1), at(left + 1, top + 1), limitedX - left);
    return math::Lerp(upper, lower, limitedY - top);
}

} // namespace sandbox
