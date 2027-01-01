#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

// 미리보기가 라이트맵을 주는 컴포넌트 LOD 하나다(LightmapPreviewDesc::entries).
struct LightmapPreviewEntry {
    explicit LightmapPreviewEntry(Allocator& allocator) noexcept : staticLights(allocator) {
    }

    LightBakeKey key;
    uint32 lod = 0;
    // LightmapPreviewDesc::atlases 번호다.
    uint32 atlas = 0;
    // 구운 메시와 그 라이트맵 UV 채널이다. 컴포넌트가 다른 것을 쓰면 이 자리의 빛이 맞지 않는다.
    AssetId mesh;
    uint32 texCoordIndex = 0;
    // atlas 안의 자리다(LightmapInstanceEntry::lightmapCoordinateScaleBias와 같다).
    Vec4 coordinateScaleBias;
    // 이 라이트맵에 빛이 든 Static 광원이다. 하나라도 동적으로 그려지고 있으면 쓰지 않는다.
    Array<LightBakeKey> staticLights;
};

} // namespace rocks
