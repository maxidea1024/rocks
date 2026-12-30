#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Lightmap/LightmapQuantization.h>

namespace rocks {

// 할당 하나의 라이트맵을 화면에서 읽는 데 필요한 값이다(Docs/Design/Ignis 14.16.1절). 게시가
// LightmapInstanceEntry로 옮긴다. 배열은 모듈 기본 allocator를 쓴다.
struct ROCKS_IGNIS_API BakedLightmapEntry {
    BakedLightmapEntry() noexcept;
    BakedLightmapEntry(BakedLightmapEntry&&) noexcept = default;
    BakedLightmapEntry& operator=(BakedLightmapEntry&&) noexcept = default;

    // BakedLightmapBuilder::Atlases의 번호다. BakeNoIndex면 구웠지만 라이트맵이 없다.
    uint32 atlas = ignis::BakeNoIndex;
    // 결과를 넣을 Level이다(BakeExtractResult::publishLevels의 번호).
    uint32 level = 0;
    // ignis::Baked…Layer bit다.
    uint32 layers = 0;
    // 라이트맵 UV를 atlas UV로 옮기는 배율(xy)과 더하는 값(zw)이다. 그림자도 같은 자리다.
    Vec4 coordinateScaleBias;
    ignis::LightmapQuantization quantization;
    // 그림자 채널마다 1 / 반그림자 폭이다.
    Vec4 invUniformPenumbraSize;
    // BakeScene::lights 번호다(오름차순).
    Array<uint32> relevantStaticLights;
    Array<uint32> irrelevantLights;
};

} // namespace rocks
