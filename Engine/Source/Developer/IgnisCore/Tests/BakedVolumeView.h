#pragma once

#include <Core/Containers/Array.h>
#include <IgnisCore/Volume/BakedVolume.h>
#include <StaticLighting/Volume/VolumeLightmapView.h>

namespace rocks::ignis::test {

// 후처리한 볼륨을 SampleVolumeLightmap이 읽는 색인과 atlas로 옮긴다. 벽돌은 x축으로 한 줄로 놓는다.
class BakedVolumeView {
public:
    static constexpr usize ColorBytes = 4;
    // atlas 한 줄에 들어가는 벽돌 수의 상한이다(색인이 8 bit다).
    static constexpr usize RowBricks = 256;

    BakedVolumeView(const BakedVolume& baked, Allocator& allocator) noexcept
        : indirection_(allocator), ambient_(allocator),
          coefficients_{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
                        Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator)},
          sky_(allocator), shadowing_(allocator) {
        const usize rows = (baked.bricks.Size() + RowBricks - 1) / RowBricks;
        view_.brickSize = BakeVolumeBrickSize;
        view_.brickDataDimensions =
            IntVec3(static_cast<int32>(RowBricks), static_cast<int32>(rows), 1) *
            BakedVolumeBrickSize;
        view_.indirectionDimensions = baked.indexCells;
        view_.bounds.min = baked.minimum;
        const double edge = baked.cellSize * BakeVolumeBrickSize;
        view_.bounds.max =
            baked.minimum +
            Vec3d(baked.indexCells.x * edge, baked.indexCells.y * edge, baked.indexCells.z * edge);
        const usize texels = CountOf(view_.brickDataDimensions);
        isReady_ = indirection_.TryResize(CountOf(baked.indexCells) * ColorBytes) &&
                   ambient_.TryResize(texels * ColorBytes) && shadowing_.TryResize(texels) &&
                   sky_.TryResize(texels * ColorBytes);
        for (Array<uint8>& layer : coefficients_) {
            isReady_ = isReady_ && layer.TryResize(texels * ColorBytes);
        }

        if (!isReady_) {
            return;
        }

        for (usize brick = 0; brick < baked.bricks.Size(); ++brick) {
            WriteIndirection(baked.bricks[brick], brick);
            WriteTexels(baked, brick);
        }

        view_.indirection = indirection_.View();
        view_.ambientVector = {graphics::PixelFormat::RG11B10Ufloat, ambient_.View()};
        for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
            view_.shCoefficients[layer] = {graphics::PixelFormat::RGBA8Unorm,
                                           coefficients_[layer].View()};
        }

        if (baked.hasSkyLayer) {
            view_.skyBentNormal = {graphics::PixelFormat::RGBA8Unorm, sky_.View()};
        }

        view_.directionalLightShadowing = {graphics::PixelFormat::R8Unorm, shadowing_.View()};
    }

    bool IsReady() const noexcept {
        return isReady_;
    }

    const VolumeLightmapView& View() const noexcept {
        return view_;
    }

private:
    static usize CountOf(const IntVec3& size) noexcept {
        return static_cast<usize>(size.x) * static_cast<usize>(size.y) * static_cast<usize>(size.z);
    }

    static usize IndexOf(const IntVec3& at, const IntVec3& size) noexcept {
        return static_cast<usize>(at.x) +
               static_cast<usize>(size.x) * (static_cast<usize>(at.y) +
                                             static_cast<usize>(size.y) * static_cast<usize>(at.z));
    }

    static void PutColor(Array<uint8>& layer, usize texel, const Color& color) noexcept {
        const uint8 bytes[ColorBytes] = {color.r, color.g, color.b, color.a};
        for (usize index = 0; index < ColorBytes; ++index) {
            layer[texel * ColorBytes + index] = bytes[index];
        }
    }

    // 벽돌은 거친 것부터라 고운 벽돌이 덮어쓴다.
    void WriteIndirection(const BakeVolumeBrick& brick, usize number) noexcept {
        const int32 cells = BakeVolumeBrickCells(brick.step);
        for (int32 z = 0; z < cells; ++z) {
            for (int32 y = 0; y < cells; ++y) {
                for (int32 x = 0; x < cells; ++x) {
                    PutColor(indirection_,
                             IndexOf(brick.cell + IntVec3(x, y, z), view_.indirectionDimensions),
                             Color(static_cast<uint8>(number % RowBricks),
                                   static_cast<uint8>(number / RowBricks), 0,
                                   static_cast<uint8>(cells)));
                }
            }
        }
    }

    void WriteTexels(const BakedVolume& baked, usize brick) noexcept {
        const IntVec3 low = IntVec3(static_cast<int32>(brick % RowBricks),
                                    static_cast<int32>(brick / RowBricks), 0) *
                            BakedVolumeBrickSize;
        const VolumeLightmapTexel* texel = baked.texels.Data() + brick * BakedVolumeBrickTexels;
        for (int32 z = 0; z < BakedVolumeBrickSize; ++z) {
            for (int32 y = 0; y < BakedVolumeBrickSize; ++y) {
                for (int32 x = 0; x < BakedVolumeBrickSize; ++x, ++texel) {
                    const usize at = IndexOf(low + IntVec3(x, y, z), view_.brickDataDimensions);
                    for (usize index = 0; index < ColorBytes; ++index) {
                        ambient_[at * ColorBytes + index] =
                            static_cast<uint8>(texel->ambient.bits >> (index * 8));
                    }

                    for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
                        PutColor(coefficients_[layer], at, texel->shCoefficients[layer]);
                    }

                    PutColor(sky_, at, texel->skyBentNormal);
                    shadowing_[at] = texel->directionalLightShadowing;
                }
            }
        }
    }

    VolumeLightmapView view_;
    Array<uint8> indirection_;
    Array<uint8> ambient_;
    Array<uint8> coefficients_[VolumeLightmapShLayerCount];
    Array<uint8> sky_;
    Array<uint8> shadowing_;
    bool isReady_ = false;
};

} // namespace rocks::ignis::test
