#include "BakeVolumeEncoder.h"

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Volume/VolumeLightmapEncode.h>

namespace rocks::ignis {

namespace BakeVolumeEncoder_cpp {

constexpr float ByteMaximum = 255.0f;
constexpr uint32 AxisCorners = 2;

// 한 축에서 texel 둘과 뒤쪽의 가중치다.
struct AxisFilter {
    AxisFilter(int32 distance, int32 spacing) noexcept
        : first(math::Min(distance / spacing, BakeVolumeBrickSize - 1)),
          weight(static_cast<float>(distance - first * spacing) / static_cast<float>(spacing)) {
    }

    float WeightOf(uint32 corner) const noexcept {
        return corner != 0 ? weight : 1.0f - weight;
    }

    int32 first;
    float weight;
};

usize TexelIndex(int32 x, int32 y, int32 z) noexcept {
    return static_cast<usize>((z * BakedVolumeBrickSize + y) * BakedVolumeBrickSize + x);
}

Vec4 ToVector(const Color& color) noexcept {
    return Vec4(static_cast<float>(color.r), static_cast<float>(color.g),
                static_cast<float>(color.b), static_cast<float>(color.a)) *
           (1.0f / ByteMaximum);
}

} // namespace BakeVolumeEncoder_cpp

ErrorCode BakeVolumeEncoder::Encode() noexcept {
    const Span<const BakeVolumeBrick> bricks = field_->Bricks();
    if (!slots_.TryResize(bricks.Size())) {
        return ErrorCode::OutOfMemory;
    }

    // 벽돌은 단계 내림차순이다. stepEnds[단계]는 그 단계까지의 벽돌 수다.
    usize stepEnds[BakeVolumeStepCount] = {};
    for (uint32 brick = 0; brick < bricks.Size(); ++brick) {
        if (field_->IsRemoved(brick)) {
            slots_[brick] = BakeVolumeField::NoBrick;
            continue;
        }

        slots_[brick] = static_cast<uint32>(out_->bricks.Size());
        if (!out_->bricks.TryPushBack(bricks[brick])) {
            return ErrorCode::OutOfMemory;
        }

        ++stepEnds[bricks[brick].step];
    }

    if (!out_->texels.TryResize(out_->bricks.Size() * BakedVolumeBrickTexels)) {
        return ErrorCode::OutOfMemory;
    }

    // 고운 벽돌이 거친 벽돌의 저장할 값을 읽으므로 단계를 하나씩 끝낸다.
    constexpr usize BricksPerSlice = 8;
    usize first = 0;
    for (uint32 step = BakeVolumeStepCount; step-- > 0;) {
        const ErrorCode error =
            ForEachSlice(*splitter_, stepEnds[step], BricksPerSlice, [&](usize index) noexcept {
                const IntVec3 low = out_->bricks[first + index].cell * BakeVolumeBrickSize;
                const int32 spacing = BakeVolumeBrickCells(step);
                VolumeLightmapTexel* texel =
                    out_->texels.Data() + (first + index) * BakedVolumeBrickTexels;
                for (int32 z = 0; z < BakedVolumeBrickSize; ++z) {
                    for (int32 y = 0; y < BakedVolumeBrickSize; ++y) {
                        for (int32 x = 0; x < BakedVolumeBrickSize; ++x) {
                            *texel++ = TexelAt(step, low + IntVec3(x, y, z) * spacing);
                        }
                    }
                }
            });
        if (error != ErrorCode::None) {
            return error;
        }

        first += stepEnds[step];
    }

    return ErrorCode::None;
}

uint32 BakeVolumeEncoder::FindCoarser(uint32 step, const IntVec3& at) const noexcept {
    const IntVec3 cells = field_->Grid().IndexCells();
    const IntVec3 high = at / BakeVolumeBrickSize;
    // 칸의 경계에 놓인 자리는 앞 칸에도 닿는다.
    const IntVec3 low(at.x % BakeVolumeBrickSize == 0 ? high.x - 1 : high.x,
                      at.y % BakeVolumeBrickSize == 0 ? high.y - 1 : high.y,
                      at.z % BakeVolumeBrickSize == 0 ? high.z - 1 : high.z);
    uint32 coarsest = BakeVolumeField::NoBrick;
    uint32 coarsestStep = step;
    for (int32 z = math::Max(low.z, 0); z <= math::Min(high.z, cells.z - 1); ++z) {
        for (int32 y = math::Max(low.y, 0); y <= math::Min(high.y, cells.y - 1); ++y) {
            for (int32 x = math::Max(low.x, 0); x <= math::Min(high.x, cells.x - 1); ++x) {
                const uint32 brick = field_->FindFinest(IntVec3(x, y, z));
                if (field_->Bricks()[brick].step > coarsestStep) {
                    coarsest = brick;
                    coarsestStep = field_->Bricks()[brick].step;
                }
            }
        }
    }

    return coarsest;
}

VolumeLightmapTexel BakeVolumeEncoder::TexelAt(uint32 step, const IntVec3& at) const noexcept {
    if (const uint32 coarser = FindCoarser(step, at); coarser != BakeVolumeField::NoBrick) {
        return FilterStored(coarser, at);
    }

    // 볼륨의 위쪽 끝에는 표본이 없다. 한 칸 안쪽의 texel을 쓴다.
    const IntVec3 extent = field_->Grid().IndexCells() * BakeVolumeBrickSize;
    const int32 spacing = BakeVolumeBrickCells(step);
    const IntVec3 inside(math::Min(at.x, extent.x - spacing), math::Min(at.y, extent.y - spacing),
                         math::Min(at.z, extent.z - spacing));
    if (inside != at) {
        return TexelAt(step, inside);
    }

    const uint32 brick = field_->FindFinest(at / BakeVolumeBrickSize);
    VolumeLightmapTexel texel =
        EncodeVolumeLightmapTexel(field_->Sample(brick, field_->Bricks()[brick].PointOf(at)));
    if (!out_->hasSkyLayer) {
        texel.skyBentNormal = Color(0, 0, 0, 0);
    }

    return texel;
}

VolumeLightmapTexel BakeVolumeEncoder::FilterStored(uint32 brick,
                                                    const IntVec3& at) const noexcept {
    using namespace BakeVolumeEncoder_cpp;
    const BakeVolumeBrick& source = field_->Bricks()[brick];
    const IntVec3 local = at - source.cell * BakeVolumeBrickSize;
    const int32 spacing = BakeVolumeBrickCells(source.step);
    const AxisFilter x(local.x, spacing);
    const AxisFilter y(local.y, spacing);
    const AxisFilter z(local.z, spacing);
    const VolumeLightmapTexel* texels =
        out_->texels.Data() + usize{slots_[brick]} * BakedVolumeBrickTexels;
    VolumeLightmapFilteredTexel sum;
    sum.directionalLightShadowing = 0.0f;
    for (uint32 corner = 0; corner < AxisCorners * AxisCorners * AxisCorners; ++corner) {
        const uint32 cornerX = corner & 1u;
        const uint32 cornerY = (corner >> 1u) & 1u;
        const uint32 cornerZ = (corner >> 2u) & 1u;
        const float weight = x.WeightOf(cornerX) * y.WeightOf(cornerY) * z.WeightOf(cornerZ);
        const VolumeLightmapTexel& texel = texels[TexelIndex(
            x.first + static_cast<int32>(cornerX), y.first + static_cast<int32>(cornerY),
            z.first + static_cast<int32>(cornerZ))];
        sum.ambient += texel.ambient.ToVector() * weight;
        for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
            sum.shCoefficients[layer] =
                sum.shCoefficients[layer] + ToVector(texel.shCoefficients[layer]) * weight;
        }

        const Vec4 sky = ToVector(texel.skyBentNormal);
        sum.skyBentNormal += Vec3(sky.x, sky.y, sky.z) * weight;
        sum.directionalLightShadowing +=
            static_cast<float>(texel.directionalLightShadowing) / ByteMaximum * weight;
    }

    VolumeLightmapTexel out = QuantizeVolumeLightmapTexel(sum);
    if (!out_->hasSkyLayer) {
        out.skyBentNormal = Color(0, 0, 0, 0);
    }

    return out;
}

} // namespace rocks::ignis
