#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>
#include <Terrain/Patches/TerrainPatchImage.h>
#include <Terrain/Patches/TerrainPatchImageChannel.h>
#include <TerrainTools/Patch/TerrainPatchUvMapping.h>

namespace rocks {

// 텍스처 패치가 읽는 텍스처의 channel 하나와 놓인 자리다(Docs/Design/Terrain 15.5절).
struct TerrainPatchTexture {
    AssetId asset;
    // TerrainPatchImageSource::Describe의 해시와 크기다. 묻지 못했으면 0이다.
    ContentHash state;
    IntVec2 size;
    TerrainPatchImageChannel channel = TerrainPatchImageChannel::Red;
    // 정점 → 텍스처 uv다.
    TerrainPatchUvMapping uv;
    // failure가 None일 때만 있다.
    SharedPtr<const TerrainPatchImage> image;
    // 읽지 못한 까닭이다. 아직 읽지 않았으면 NotReady다.
    ErrorCode failure = ErrorCode::NotReady;

    // 크기와 해시를 아는지다. 모르면 패치가 놓이는 정점도 확실하지 않다.
    bool IsDescribed() const noexcept {
        return state != ContentHash{};
    }

    // 정점 (x, y)의 값이다. image가 있어야 한다.
    double At(int32 x, int32 y) const noexcept {
        return image->Sample(uv.At(x, y));
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
