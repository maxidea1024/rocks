#include <Base/Compiler.h>
#include "LevelLightingCopy.h"

// 등록부 테이블 사본의 깊은 복사다(Docs/Design/Ignis 14.6.8절).
namespace rocks {

namespace {

template <class T>
Result<void> CopyLightingArray(Array<T>& to, const Array<T>& from) noexcept {
    to.Clear();
    return to.TryAppend(from.View());
}

} // namespace

Result<void> CopyLightmapInstanceEntry(LightmapInstanceEntry& to,
                                       const LightmapInstanceEntry& from) noexcept {
    to.key = from.key;
    to.lod = from.lod;
    to.atlas = from.atlas;
    to.lightmapCoordinateScaleBias = from.lightmapCoordinateScaleBias;
    to.shadowmapCoordinateScaleBias = from.shadowmapCoordinateScaleBias;
    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        to.scaleVectors[index] = from.scaleVectors[index];
        to.addVectors[index] = from.addVectors[index];
    }

    to.shadowChannelMask = from.shadowChannelMask;
    to.invUniformPenumbraSize = from.invUniformPenumbraSize;
    if (auto copied = CopyLightingArray(to.irrelevantLights, from.irrelevantLights); !copied) {
        return copied;
    }

#if ROCKS_WITH_EDITOR_DATA
    to.inputFingerprint = from.inputFingerprint;
    return CopyLightingArray(to.relevantStaticLights, from.relevantStaticLights);
#else
    return Result<void>::Success();
#endif
}

Result<void> CopyVolumeLightmapEntry(VolumeLightmapEntry& to,
                                     const VolumeLightmapEntry& from) noexcept {
    to.levelInstance = from.levelInstance;
    VolumeLightmapData& data = to.data;
    const VolumeLightmapData& source = from.data;
    data.bounds = source.bounds;
    data.indirectionDimensions = source.indirectionDimensions;
    data.indirection = source.indirection;
    data.brickSize = source.brickSize;
    data.brickDataDimensions = source.brickDataDimensions;
    data.ambientVector = source.ambientVector;
    for (uint32 index = 0; index < VolumeLightmapShLayerCount; ++index) {
        data.shCoefficients[index] = source.shCoefficients[index];
    }

    data.skyBentNormal = source.skyBentNormal;
    data.directionalLightShadowing = source.directionalLightShadowing;
    if (auto copied = CopyLightingArray(data.subLevelBrickPositions, source.subLevelBrickPositions);
        !copied) {
        return copied;
    }

    if (auto copied =
            CopyLightingArray(data.indirectionOriginalValues, source.indirectionOriginalValues);
        !copied) {
        return copied;
    }

#if ROCKS_WITH_EDITOR_DATA
    return CopyLightingArray(data.includedStaticLights, source.includedStaticLights);
#else
    return Result<void>::Success();
#endif
}

} // namespace rocks
