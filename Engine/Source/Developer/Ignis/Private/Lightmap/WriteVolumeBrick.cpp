#include "WriteVolumeBrick.h"

#include <IgnisCore/Volume/BakedVolume.h>

namespace rocks::bake_publish {

namespace WriteVolumeBrick_cpp {

void PutColor(uint8* layer, usize texel, const Color& color) noexcept {
    uint8* const bytes = layer + texel * VolumeColorBytes;
    bytes[0] = color.r;
    bytes[1] = color.g;
    bytes[2] = color.b;
    bytes[3] = color.a;
}

void PutTexel(const VolumeLightmapTexel& texel, bool hasSkyLayer, usize at,
              const VolumeBrickBytes& out) noexcept {
    constexpr uint32 BitsPerByte = 8;
    for (usize index = 0; index < VolumeColorBytes; ++index) {
        out.ambientVector[at * VolumeColorBytes + index] =
            static_cast<uint8>(texel.ambient.bits >> (index * BitsPerByte));
    }

    for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
        PutColor(out.shCoefficients[layer], at, texel.shCoefficients[layer]);
    }

    if (hasSkyLayer) {
        PutColor(out.skyBentNormal, at, texel.skyBentNormal);
    }

    out.directionalLightShadowing[at] = texel.directionalLightShadowing;
}

} // namespace WriteVolumeBrick_cpp

void WriteVolumeBrickCells(const ignis::BakedVolume& baked, const ignis::BakeVolumeBrick& brick,
                           const IntVec3& slot, uint8* indirection) noexcept {
    const int32 cells = ignis::BakeVolumeBrickCells(brick.step);
    const Color value(static_cast<uint8>(slot.x), static_cast<uint8>(slot.y),
                      static_cast<uint8>(slot.z), static_cast<uint8>(cells));
    for (int32 z = 0; z < cells; ++z) {
        for (int32 y = 0; y < cells; ++y) {
            for (int32 x = 0; x < cells; ++x) {
                WriteVolumeBrick_cpp::PutColor(
                    indirection, VolumeCellIndex(brick.cell + IntVec3(x, y, z), baked.indexCells),
                    value);
            }
        }
    }
}

void WriteVolumeBrickTexels(const ignis::BakedVolume& baked, usize brick,
                            const IntVec3& atlasBricks, const IntVec3& slot,
                            const VolumeBrickBytes& out) noexcept {
    constexpr int32 Size = ignis::BakedVolumeBrickSize;
    const IntVec3 low = slot * Size;
    const IntVec3 atlas = atlasBricks * Size;
    const VolumeLightmapTexel* texel = baked.texels.Data() + brick * ignis::BakedVolumeBrickTexels;
    for (int32 z = 0; z < Size; ++z) {
        for (int32 y = 0; y < Size; ++y) {
            const usize row = VolumeCellIndex(low + IntVec3(0, y, z), atlas);
            for (usize x = 0; x < static_cast<usize>(Size); ++x, ++texel) {
                WriteVolumeBrick_cpp::PutTexel(*texel, baked.hasSkyLayer, row + x, out);
            }
        }
    }
}

} // namespace rocks::bake_publish
