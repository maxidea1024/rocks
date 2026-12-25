#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <Terrain/Patches/TerrainPatchImage.h>
#include <Terrain/Patches/TerrainPatchImageChannel.h>
#include <TerrainTools/Patch/TerrainPatchUvMapping.h>

namespace rocks {

// 텍스처 패치가 읽는 텍스처나 내부 데이터의 channel 하나와 놓인 자리다(Docs/Design/Terrain 15.5절,
// 15.9절).
struct TerrainPatchTexture {
    // 텍스처 에셋의 id이거나, isInternal이면 내부 데이터의 id다.
    Guid id;
    bool isInternal = false;
    // 내부 데이터다. 텍스처 에셋이거나 패치에 그 데이터가 없으면 null이다.
    SharedPtr<const TerrainPatchData> data;
    // TerrainPatchImageSource::Describe나 내부 데이터의 해시와 크기다. 모르면 0이다.
    ContentHash state;
    IntVec2 size;
    // 내부 데이터면 Alpha는 데이터의 alpha이고 나머지는 값이다.
    TerrainPatchImageChannel channel = TerrainPatchImageChannel::Red;
    // 정점 → 텍스처 uv다.
    TerrainPatchUvMapping uv;
    // 텍스처 에셋의 푼 값이다. failure가 None일 때만 있고, 내부 데이터는 data에서 바로 읽는다.
    SharedPtr<const TerrainPatchImage> image;
    // 읽지 못한 까닭이다. 아직 읽지 않았으면 NotReady다.
    ErrorCode failure = ErrorCode::NotReady;

    // 크기와 해시를 아는지다. 모르면 패치가 놓이는 정점도 확실하지 않다.
    bool IsDescribed() const noexcept {
        return state != ContentHash{};
    }

    // 정점 (x, y)의 값이다. failure가 None이어야 한다.
    double At(int32 x, int32 y) const noexcept {
        const Vec2d place = uv.At(x, y);
        if (!data) {
            return image->Sample(place);
        }

        return channel == TerrainPatchImageChannel::Alpha ? data->SampleAlpha(place)
                                                          : data->Sample(place);
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
